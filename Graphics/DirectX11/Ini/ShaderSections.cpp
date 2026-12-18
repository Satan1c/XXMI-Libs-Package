#include "../IniHandler.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniSectionRules.h"
#include "../../../Script/Ini/ShaderOverrideParse.h"
#include "../../../Script/Host/IniHost.h"

#include <algorithm>
#include <set>
#include <string>
#include <sstream>
#include <stdexcept>
#include <pcre2.h>

#include "Core/Logging/log.h"
#include "../globals.h"
#include "../Commands/CommandList.h"
#include "../Shaders/ShaderRegex.h"

#include <vector>

#include "IniShared.h"
#include "ShaderSections.h"
#include "CommandListSections.h"

void ParseShaderOverrideSections()
{
	// The override map may be reloaded while the game is running.
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->shaders_d3d11.shader_override_generation++;

	xxmi::ParseShaderOverrideSections(ini_sections, G->shaders_d3d11.mShaderOverrideMap,
		[](const wchar_t *id, CommandList *pre, CommandList *post, const wchar_t *keys[]) {
			ParseCommandList(id, pre, post, keys);
		},
		[](const wchar_t *id, const wchar_t *key, const wchar_t *value, CommandList *program, const wstring *ini_namespace) {
			ParseCommandListLine(id, key, value, nullptr, program, ini_namespace);
		},
		LogIniHostInfo, WarnIniParser,
		[](const wstring &message) { LogOverlay(LOG_NOTICE, "%S", message.c_str()); });

	G->shaders_d3d11.shader_override_generation++;
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Oh C++, do you really not have a .split() in your standard library?
static std::vector<std::wstring> split_string(const std::wstring *str, wchar_t sep)
{
	std::wistringstream tokens(*str);
	std::wstring token;
	std::vector<std::wstring> list;

	while (std::getline(tokens, token, sep))
		list.push_back(token);

	return list;
}
static std::vector<std::string> split_string(const std::string *str, char sep)
{
	std::istringstream tokens(*str);
	std::string token;
	std::vector<std::string> list;

	while (std::getline(tokens, token, sep))
		list.push_back(token);

	return list;
}

template <typename T>
static std::set<T> vec_to_set(const std::vector<T> &v)
{
	return std::set<T>(v.begin(), v.end());
}

static uint32_t hash_ini_section(uint32_t hash, const wstring *sname)
{
	IniSectionVector *svec = nullptr;
	IniSectionVector::iterator entry;

	hash = crc32c_hw(hash, sname->c_str(), sname->size() * sizeof(wchar_t));

	GetIniSection(&svec, sname->c_str());
	for (entry = svec->begin(); entry < svec->end(); entry++) {
		hash = crc32c_hw(hash, entry->raw_line.c_str(), entry->raw_line.size() * sizeof(wchar_t));
	}

	return hash;
}

// List of keys in [ShaderRegex] sections that are processed in this function.
// Used by ParseCommandList to find any unrecognised lines.
const wchar_t *ShaderRegexIniKeys[] = {
	L"shader_model",
	L"temps",
	L"filter_index",
	// L"type" =asm/hlsl? I'd rather not encourage autofixes on HLSL shaders,
	// because there is too much potential for trouble
	nullptr
};
static bool parse_shader_regex_section_main(const std::wstring *section_id, ShaderRegexGroup *regex_group)
{
	std::string setting;
	std::vector<std::string> items;

	if (!GetIniStringAndLog(section_id->c_str(), L"shader_model", nullptr, &setting)) {
		IniWarningW(L"RegEx section missing shader_model\n - [%ls]\n", section_id->c_str());
		return false;
	}
	regex_group->shader_models = vec_to_set(split_string(&setting, ' '));

	if (GetIniStringAndLog(section_id->c_str(), L"temps", nullptr, &setting))
		regex_group->temp_regs = vec_to_set(split_string(&setting, ' '));

	regex_group->ini_section = *section_id;

	regex_group->filter_index = GetIniFloat(section_id->c_str(), L"filter_index", FLT_MAX, nullptr);

	ParseCommandList(section_id->c_str(), &regex_group->command_list, &regex_group->post_command_list, ShaderRegexIniKeys);
	return true;
}

static bool parse_shader_regex_section_pattern(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	ShaderRegexPattern *regex_pattern;
	std::wstring *wline;
	std::string aline, pattern;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters in the first place,
		// but we have to change types all over the place to fix that,
		// which is a large and risky refactoring job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		pattern.append(aline);
	}

	// We also want to show the final pattern used for the regex with all the newlines, blank lines,
	// initial whitespace and ini file comments stripped,
	// so that if there is a problem the user can see exactly what we used. This will look ugly,
	// but will make errors like missing \n or \s+ easier to spot.
	LogInfo("--------- final pcre2 regex pattern used after ini parsing ---------\n");
	LogInfo("%s\n", pattern.c_str());
	LogInfo("--------------------------------------------------------------------\n");

	regex_pattern = &regex_group->patterns[*pattern_id];
	if (!regex_pattern->compile(&pattern))
		return false;

	if (regex_pattern->named_group_overlaps(regex_group->temp_regs)) {
		IniWarningW(L"Named capture group overlaps with temp regs!\n - [%ls]\n", section_id->c_str());
		return false;
	}

	// TODO: Also check for overlapping named capture groups between
	// patterns in a single regex group.

	// PCRE2_INFO_ALLOPTIONS reports the final compiled option set.
	// Log it after compilation so users can see what pcre2 actually settled on
	// (caseless, multiline, etc.) rather than what we requested.
	{
		uint32_t all_options = 0;
		if (regex_pattern->regex &&
				pcre2_pattern_info(regex_pattern->regex.get(), PCRE2_INFO_ALLOPTIONS, &all_options) == 0)
			LogInfoW(L"  final PCRE2 options for [%ls]: 0x%08x\n", section_id->c_str(), all_options);
	}

	return true;
}

static bool parse_shader_regex_section_declarations(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	std::wstring *wline;
	std::string aline;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters in the first place,
		// but we have to change types all over the place to fix that,
		// which is a large and risky refactoring job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		regex_group->declarations.push_back(aline);
	}

	return true;
}

static bool parse_shader_regex_section_replace(const std::wstring *section_id, const std::wstring *pattern_id, ShaderRegexGroup *regex_group)
{
	IniSectionVector *section = nullptr;
	IniSectionVector::iterator entry;
	ShaderRegexPattern *regex_pattern;
	std::wstring *wline;
	std::string aline;

	try {
		regex_pattern = &regex_group->patterns.at(*pattern_id);
	} catch (std::out_of_range) {
		IniWarningW(L"Missing corresponding pattern section\n - [%ls]\n", section_id->c_str());
		return false;
	}

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		// FIXME: ini parser shouldn't be converting to wide characters in the first place,
		// but we have to change types all over the place to fix that,
		// which is a large and risky refactoring job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		regex_pattern->replace.append(aline);
	}

	// Similar to above we want to see the final substitution string after ini parsing,
	// especially to help spot missing newlines. TODO:
	// Add an option to automatically add newlines after every ini line.
	LogInfo("--------- final pcre2 replace string used after ini parsing ---------\n");
	LogInfo("%s\n", regex_pattern->replace.c_str());
	LogInfo("---------------------------------------------------------------------\n");

	regex_pattern->do_replace = true;
	return true;
}

static ShaderRegexGroup* get_regex_group(std::wstring *regex_id, bool allow_creation)
{
	if (allow_creation)
		return &shader_regex_groups[*regex_id];

	try {
		return &shader_regex_groups.at(*regex_id);
	} catch (std::out_of_range) {
		IniWarningW(L"Missing section\n - [%ls]\n", regex_id->c_str());
		return nullptr;
	}
}

// Bo3b: 
//   If we have a bad parse,
//	 we could wind up with a dangling half-baked command list that would crash.
//	 Now also clearing them on error exit.
static void delete_regex_group(std::wstring* regex_id)
{
	ShaderRegexGroups::iterator i;

	i = shader_regex_groups.find(*regex_id);
	if (i != shader_regex_groups.end())
	{
		auto it = std::find(registered_command_lists.begin(), registered_command_lists.end(), &i->second.command_list);
		if (it != registered_command_lists.end())
			registered_command_lists.erase(it);
		it = std::find(registered_command_lists.begin(), registered_command_lists.end(), &i->second.post_command_list);
		if (it != registered_command_lists.end())
			registered_command_lists.erase(it);

		i->second.command_list.clear();
		i->second.post_command_list.clear();
	}
	shader_regex_groups.erase(i);
}

void ParseShaderRegexSections()
{
	IniSections::iterator lower, upper, i;
	const std::wstring *section_id;
	std::wstring section_prefix, section_suffix;
	std::vector<std::wstring> subsection_names;
	ShaderRegexGroup *regex_group;
	ShaderRegexGroups::iterator j;
	size_t namespace_endpos = 0;
	uint32_t hash = 0;

	begin_shader_regex_compile_cache_reload();
	shader_regex_group_index.clear();
	shader_regex_groups.clear();

	// Hash any settings that may alter assembly or otherwise have an effect on ShaderRegex to invalidate the cache if these change:
	hash = crc32c_hw(hash, &G->shaders.assemble_signature_comments, sizeof(G->shaders.assemble_signature_comments));
	hash = crc32c_hw(hash, &G->shaders.disassemble_undecipherable_custom_data, sizeof(G->shaders.disassemble_undecipherable_custom_data));
	hash = crc32c_hw(hash, &G->shaders.patch_cb_offsets, sizeof(G->shaders.patch_cb_offsets));

	lower = ini_sections.lower_bound(wstring(L"ShaderRegex"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderRegex"));
	for (i = lower; i != upper; i++) {
		section_id = &i->first;
		LogInfo("[%S]\n", section_id->c_str());

		hash = hash_ini_section(hash, section_id);

		// namespaced sections may have a dot in the namespace,
		// so we only split the string after the namespace text
		namespace_endpos = xxmi::get_section_namespace_endpos(ini_sections, section_id->c_str());
		section_prefix = section_id->substr(0, namespace_endpos);
		section_suffix = section_id->substr(namespace_endpos);
		subsection_names = split_string(&section_suffix, L'.');
		if (subsection_names.size())
			subsection_names[0] = section_prefix + subsection_names[0];
		else
			subsection_names.push_back(section_prefix);

		regex_group = get_regex_group(&subsection_names[0], subsection_names.size() == 1);
		if (!regex_group)
			continue;

		switch (subsection_names.size()) {
			case 1:
				if (parse_shader_regex_section_main(section_id, regex_group))
					continue;
				break;
			case 2:
				if (!_wcsicmp(subsection_names[1].c_str(), L"Pattern")) {
					// TODO: Allow multiple patterns per regex group,
					// but not before our custom substitution logic is implemented to allow named capture groups matched in one pattern to be substituted into another,
					// and ensure that identically named groups match in all patterns.
					//
					// Until then,
					// the user will just have to write longer regex patterns and substitutions to match everything they need in one go.
					if (parse_shader_regex_section_pattern(section_id, &subsection_names[1], regex_group))
						continue;
				} else if (!_wcsicmp(subsection_names[1].c_str(), L"InsertDeclarations")) {
					if (parse_shader_regex_section_declarations(section_id, &subsection_names[1], regex_group))
						continue;
				}
				break;
			case 3:
				if (!_wcsnicmp(subsection_names[1].c_str(), L"Pattern", 7)
				 && !_wcsicmp(subsection_names[2].c_str(), L"Replace")) {
					if (parse_shader_regex_section_replace(section_id, &subsection_names[1], regex_group))
						continue;
				}
				break;
		}


		// We delete the whole regex data structure if any of the subsections are not present,
		// or fail to parse or compile so that we don't end up applying an incomplete regex to any shaders.
		IniWarningW(L"Disabling entire shader regex group\n - [%ls]\n", subsection_names[0].c_str());
		delete_regex_group(&subsection_names[0]);
	}
	finish_shader_regex_compile_cache_reload();

	// When we load ShaderRegex metadata from the cache we need to look up the command lists and filter_index from the data structures.
	// The shader_regex_hash means we know the data structures should be identical to when the shader was first cached,
	// and since shader_regex_groups is sorted the order should be the same too.
	// Copy pointers to each of the groups to a vector so we can look them up directly without iterating over the map:
	shader_regex_hash = hash;
	LogInfo("ShaderRegex hash: %08x\n", shader_regex_hash);
	for (j = shader_regex_groups.begin(); j != shader_regex_groups.end(); j++)
		shader_regex_group_index.push_back(&j->second);

	// Background jobs match against this copy, never the groups above:
	publish_shader_regex_rules();
}
