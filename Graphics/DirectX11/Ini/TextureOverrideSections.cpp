#include "../IniHandler.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniSectionRules.h"
#include "../../../Script/Ini/TextureOverrideParse.h"

#include <algorithm>
#include <string>
#include <cerrno>
#include <memory>
#include <set>

#include "Core/Logging/log.h"
#include "../globals.h"
#include "../Commands/CommandList.h"
#include "../Commands/PartitionedListGates.h"
#include "../../../Platform/Windows/Sound/SoundEngine.h"
#include "../Shaders/ShaderRegex.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"

#include <vector>

#include "IniShared.h"
#include "TextureOverrideSections.h"
#include "CommandListSections.h"

static const xxmi::TextureOverrideParsePolicy texture_override_parse_policy = {
	LogIniHostInfo, WarnIniParser,
	[](const wstring &message) { LogOverlayW(LOG_DIRE, L"%ls", message.c_str()); },
};

static void parse_texture_override_common(const wchar_t *id, TextureOverride *override, bool register_command_lists)
{
	{
		AccumulatedPhaseTimer::Slice getters_slice(reload_sub_timers.texture_override_getters);
		if (!xxmi::ParseTextureOverrideCommon(id, override, G->resources.allow_buffer_resize, texture_override_parse_policy))
			return;
	}

	AccumulatedPhaseTimer::Slice command_list_slice(reload_sub_timers.texture_override_command_list);
	ParseCommandList(id, &override->command_list, &override->post_command_list, xxmi::TextureOverrideIniKeys, register_command_lists);
}

static void parse_texture_override_fuzzy_match(const wchar_t *section)
{
	FuzzyMatchResourceDesc *fuzzy = new FuzzyMatchResourceDesc(section);
	if (!xxmi::ParseTextureOverrideFuzzyMatch(section, fuzzy, texture_override_parse_policy)) {
		delete fuzzy;
		return;
	}

	parse_texture_override_common(section, fuzzy->texture_override, true);

	if (!G->shaders_d3d11.mFuzzyTextureOverrides.insert(std::shared_ptr<FuzzyMatchResourceDesc>(fuzzy)).second) {
		IniWarning("BUG: Unexpected error inserting fuzzy texture override\n");
		DoubleBeepExit();
	}
}

static void warn_if_duplicate_texture_hash(TextureOverride *override, uint32_t hash)
{
	TextureOverrideMap::iterator i;
	TextureOverrideList::iterator j;

	if (override->has_draw_context_match || override->has_match_priority)
		return;

	i = lookup_textureoverride(hash);
	if (i == G->shaders_d3d11.mTextureOverrideMap.end())
		return;

	for (j = i->second.begin(); j != i->second.end(); j++) {
		if (&(*j) == override)
			continue;

		// Duplicate hashes are permitted (or at least not warned about) for: 1.
		// Fuzzy resource description matching (no hash - will have bailed above) 2.
		// Draw context matching 3. Whenever a match_priority has been specified
		if (j->has_draw_context_match || j->has_match_priority)
			continue;

		IniWarningW(L"Possible Mod Conflict: Duplicate TextureOverride hash=%08lx\n"
			   "[%ls]\n"
			   "[%ls]\n"
			   "If this is intentional, add a match_priority=n to suppress warning and disambiguate order\n",
			   hash, j->ini_section.c_str(), override->ini_section.c_str());
	}
}

static void index_byte_width_override(TextureOverride* override, uint32_t hash, map<uint32_t, int>& max_byte_width_map)
{
	map<uint32_t, int>::iterator max_byte_width;

	max_byte_width = max_byte_width_map.find(hash);
	if (max_byte_width == max_byte_width_map.end() || max_byte_width->second < override->override_byte_width) {
		max_byte_width_map[hash] = override->override_byte_width;
	}
}

static void update_byte_width_overrides(map<uint32_t, int>& max_byte_width_map)
{
	map<uint32_t, int>::iterator max_byte_width;

	TextureOverrideMap::iterator i;
	TextureOverrideList::iterator j;
	TextureOverride* t;

	for (max_byte_width = max_byte_width_map.begin(); max_byte_width != max_byte_width_map.end(); max_byte_width++) {
		//IniWarningW(L"Evaluated target size for %08lx buffer: %d", max_byte_width->first, max_byte_width->second);

		i = lookup_textureoverride(max_byte_width->first);

		if (i == G->shaders_d3d11.mTextureOverrideMap.end())
			return;

		for (j = i->second.begin(); j != i->second.end(); j++) {
			t = &(*j);
			if (t->override_byte_width < max_byte_width->second) {
				//IniWarningW(L"Updated target size for %08lx buffer: %d -> %d\n - [%ls]\n", max_byte_width->first, t->override_byte_width, max_byte_width->second, t->ini_section.c_str());
				t->override_byte_width = max_byte_width->second;
			}
			//else { IniWarningW(L"Skipped target size update for %08lx buffer (%d -> %d)!\n - [%ls]\n", max_byte_width->first, t->override_byte_width, max_byte_width->second, t->ini_section.c_str()); }
		}
	}
}

void ParseTextureOverrideSections()
{
	IniSections::iterator lower, upper, i;
	const wchar_t *id;
	TextureOverride *override;
	uint32_t hash;
	bool found;
	map<uint32_t, int> max_byte_width_map;

	// Lock entire routine, this can be re-inited.  These shaderoverrides
	// are unlikely to be changing much, but for consistency.
	//  We actually already lock the entire config reload, so this is redundant -DSS
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	G->shaders_d3d11.mTextureOverrideMap.clear();
	G->shaders_d3d11.mFuzzyTextureOverrides.clear();
	InvalidateTextureOverrideCandidates();

	lower = ini_sections.lower_bound(wstring(L"TextureOverride"));
	upper = prefix_upper_bound(ini_sections, wstring(L"TextureOverride"));

	for (i = lower; i != upper; i++) {
		id = i->first.c_str();

		LogInfo("[%S]\n", id);

		bool has_fuzzy_match_keys;
		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_hash);
			hash = (uint32_t)GetIniHash(id, L"Hash", 0, &found);
			has_fuzzy_match_keys = xxmi::TextureOverrideHasFuzzyKeys(ini_sections, id);
		}
		if (!found) {
			if (has_fuzzy_match_keys) {
				parse_texture_override_fuzzy_match(id);
				continue;
			}

			IniWarningW(L"Section missing Hash= or valid match options\n - [%ls]\n", id);
			continue;
		}

		if (has_fuzzy_match_keys)
			IniWarningW(L"Cannot use hash= and match options together!\n - [%ls]\n", id);

		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);
			G->shaders_d3d11.mTextureOverrideMap[hash].emplace_back(); // C++ gotcha: invalidates pointers into the vector
			override = &G->shaders_d3d11.mTextureOverrideMap[hash].back();
			override->ini_section = id;
		}

		// Important that we do *not* register the command lists yet:
		parse_texture_override_common(id, override, false);

		{
			AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);

			// Warn if same hash is used two or more times in sections that do not have a draw context match or match_priority:
			warn_if_duplicate_texture_hash(override, hash);

			// Record the largest `override_byte_width` value for the hash.
			if (override->override_byte_width != -1) {
				index_byte_width_override(override, hash, max_byte_width_map);
			}
		}
	}

	AccumulatedPhaseTimer::Slice finish_slice(reload_sub_timers.texture_override_finish);

	// Apply the largest per-hash buffer size overridesto all relevant TextureOverride sections.
	update_byte_width_overrides(max_byte_width_map);

	for (auto &tolkv : G->shaders_d3d11.mTextureOverrideMap) {
		// Sort the TextureOverride sections sharing the same hash to ensure we get consistent results when processing them.
		// TextureOverrideLess will sort by priority first and ini section name second.
		// We can't use a std::set to keep this sorted, because std::set makes it const,
		// but the TextureOverride will be mutated later and that just becomes a horrible mess.
		// We could do a more efficient insertion sort,
		// but given this cost is only paid on launch and config reload I'd rather keep the sorting down here at the end:
		std::sort(tolkv.second.begin(), tolkv.second.end(), TextureOverrideLess);

		// We cannot register the non-fuzzy TextureOverride command lists automatically when parsing them like we do for other command lists,
		// because the command lists will move around in memory as more TextureOverride sections are added to the vector,
		// and again when the vector is sorted... Thanks C++
		//
		// Might be worthwhile considering changing the data structure to hold pointers so it can rearrange the pointers however it likes without changing the TextureOverrides they point to,
		// similar to how the CommandList data structures work.
		for (TextureOverride &to : tolkv.second) {
			registered_command_lists.push_back(&to.command_list);
			registered_command_lists.push_back(&to.post_command_list);
		}
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Caches TextureOverrides with match_index_count and match_vertex_count along with hash for fast lookup.
// Used in buffer region hashes tracking system.
void BuildTextureOverrideDrawMaps()
{
	G->shaders_d3d11.mTextureOverrideDrawIndexMap.clear();
	G->shaders_d3d11.mTextureOverrideDrawVertexMap.clear();

	for (auto& pair : G->shaders_d3d11.mTextureOverrideMap)
	{
		uint32_t hash = pair.first;
		TextureOverrideList& list = pair.second;

		for (TextureOverride& ov : list)
		{
			if (ov.match_index_count.op == FuzzyMatchOp::EQUAL && ov.match_index_count.rhs_type1 == FuzzyMatchOperandType::VALUE) {
				G->shaders_d3d11.mTextureOverrideDrawIndexMap[ov.match_index_count.val].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}
			if (ov.match_vertex_count.op == FuzzyMatchOp::EQUAL && ov.match_vertex_count.rhs_type1 == FuzzyMatchOperandType::VALUE) {
				G->shaders_d3d11.mTextureOverrideDrawVertexMap[ov.match_vertex_count.val].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}
		}
	}
}
