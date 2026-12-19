#include "ShaderRegex.h"
#include "ShaderRegexJit.h"
#include "../Commands/CommandList.h"
#include "../globals.h" // For ShaderOverride; move to a separate header (see backlog)
#include "Core/Logging/log.h"
#include "../../../Core/ShaderStage.h"

#include <algorithm>
#include <iterator>
#include <map>

ShaderRegexGroups shader_regex_groups;
std::vector<ShaderRegexGroup*> shader_regex_group_index;
uint32_t shader_regex_hash;

namespace {
	struct CompiledRegexCacheEntry {
		std::shared_ptr<pcre2_code> code;
		uint64_t last_used_reload = 0;
	};
	std::map<std::string, CompiledRegexCacheEntry> compiled_regex_cache;
	uint64_t regex_cache_reload = 0;
	const uint32_t regex_compile_options = PCRE2_CASELESS | PCRE2_MULTILINE;
}

void begin_shader_regex_compile_cache_reload()
{
	++regex_cache_reload;
}

void finish_shader_regex_compile_cache_reload()
{
	for (auto entry = compiled_regex_cache.begin(); entry != compiled_regex_cache.end();) {
		if (entry->second.last_used_reload != regex_cache_reload)
			entry = compiled_regex_cache.erase(entry);
		else
			++entry;
	}
}

static void log_pcre2_error_nonl(int err, const char *fmt, ...)
{
	PCRE2_UCHAR buf[120]; // doco says "120 code units is ample"
	va_list ap;

	pcre2_get_error_message(err, buf, sizeof(buf));

	va_start(ap, fmt);
	vLogWarning(fmt, ap);
	va_end(ap);

	LogWarning(": %s\n", buf);
}

// The std::string-only text transforms (get_shader_model, find_dcl_end,
// insert_declarations, find_dcl_temps, get_dcl_temps, update_dcl_temps)
// moved to Core/ShaderRegexText.h, which ShaderRegex.h now includes. The
// LogInfo lines the originals printed are dropped there (they described
// parse-time state the portable header must not reach for).
using xxmi::core::find_dcl_end;
using xxmi::core::find_dcl_temps;
using xxmi::core::get_dcl_temps;
using xxmi::core::insert_declarations;
using xxmi::core::record_shader_regex_outcome;
using xxmi::core::ShaderRegexOutcome;
using xxmi::core::update_dcl_temps;

ShaderRegexPattern::ShaderRegexPattern() :
	do_replace(false)
{
}

bool ShaderRegexPattern::compile(std::string *pattern)
{
	uint32_t name_table_entry_size;
	uint32_t name_table_count;
	uint32_t i;
	PCRE2_SPTR name_table;
	PCRE2_SIZE err_off;
	int err;

	// CASELESS is for compatibility with d3dcompiler_46 & 47 without
	// having to always remember to account for the dcl_constantbuffer
	// differences:
	auto cached = compiled_regex_cache.find(*pattern);
	if (cached != compiled_regex_cache.end()) {
		regex = cached->second.code;
		cached->second.last_used_reload = regex_cache_reload;
	} else {
		pcre2_code *compiled = pcre2_compile((PCRE2_SPTR)pattern->c_str(),
				pattern->length(), // or PCRE2_ZERO_TERMINATED
				regex_compile_options,
				&err, &err_off, nullptr);
		if (!compiled) {
			log_pcre2_error_nonl(err, "  WARNING: PCRE2 regex compilation failed at offset %u", (unsigned)err_off);
			return false;
		}
		regex = std::shared_ptr<pcre2_code>(compiled, pcre2_code_free);

		// COMPLETE enables JIT for the matching mode used by pcre2_match.
		// JIT failure is non-fatal: pcre2_match can use the interpreter.
		// Check whether pcre2 was built with JIT support and whether this pattern was actually JIT-compiled (JITSIZE non-zero),
		// as there is no per-match signal without a JIT callback + stack:
		pcre2_jit_compile(regex.get(), PCRE2_JIT_COMPLETE);
		uint32_t jit_supported = 0;
		uint32_t jitsize = 0;
		if (pcre2_config(PCRE2_CONFIG_JIT, &jit_supported) == 0 && jit_supported &&
				pcre2_pattern_info(regex.get(), PCRE2_INFO_JITSIZE, &jitsize) == 0 &&
				jitsize != 0)
			LogInfo("  PCRE2 JIT compiled (%u bytes), matches will use JIT code\n", jitsize);
		else
			LogInfo("  PCRE2 JIT not used for this pattern, falling back to interpreter\n");

		compiled_regex_cache[*pattern] = { regex, regex_cache_reload };
	}

	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMECOUNT, &name_table_count);
	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMEENTRYSIZE, &name_table_entry_size);
	pcre2_pattern_info(regex.get(), PCRE2_INFO_NAMETABLE, &name_table);

	static_assert(PCRE2_CODE_UNIT_WIDTH == 8, "Need to fix name table parsing for non-8bit pcre2");
	for (i = 0; i < name_table_count; i++)
		named_capture_groups.insert(std::string((char*)(name_table + name_table_entry_size*i + 2)));

	return true;
}

bool ShaderRegexPattern::named_group_overlaps(ShaderRegexTemps &other_set)
{
	ShaderRegexTemps intersection;

	// C++ why you be so verbose?
	std::set_intersection(
				named_capture_groups.begin(),
				named_capture_groups.end(),
				other_set.begin(),
				other_set.end(),
				std::inserter(intersection, intersection.begin()));

	return intersection.size() != 0;
}

ShaderRegexOutcome ShaderRegexPattern::matches(std::string *asm_text) const
{
	pcre2_match_data *match_data = nullptr;
	ShaderRegexOutcome outcome = ShaderRegexOutcome::NoMatch;
	int rc;

	match_data = pcre2_match_data_create_from_pattern(regex.get(), nullptr);

	// Uses the compiled JIT code when this matching mode is supported and otherwise falls back to the interpreter.
	rc = shader_regex_match(regex.get(), (PCRE2_SPTR)asm_text->c_str(), asm_text->length(), match_data);
	if (rc == PCRE2_ERROR_NOMATCH)
		goto out_free;
	if (rc < 0) {
		log_pcre2_error_nonl(rc, "  WARNING: regex match error");
		outcome = ShaderRegexOutcome::Error;
		goto out_free;
	}

	outcome = ShaderRegexOutcome::Matched;

out_free:
	pcre2_match_data_free(match_data);
	return outcome;
}

static void replacement_search_and_replace(std::string &str, std::string *search, std::string *replace)
{
	size_t pos;

	for (pos = str.find(*search); pos != std::string::npos; pos = str.find(*search, pos + 1)) {
		if (pos > 0 && (str[pos-1] == '$' || str[pos-1] == '\\'))
			continue;

		str.replace(pos, search->length(), *replace);
	}
}

static void substitute_temp_regs(std::string &replacement, const ShaderRegexTemps *temp_regs, unsigned dcl_temps)
{
	ShaderRegexTemps::const_iterator i;
	unsigned tmp_reg = dcl_temps;
	std::string search_str, repl_str;

	for (i = temp_regs->begin(); i != temp_regs->end(); i++, tmp_reg++) {
		repl_str = std::string("r") + std::to_string(tmp_reg);

		search_str = std::string("$") + *i;
		replacement_search_and_replace(replacement, &search_str, &repl_str);

		search_str = std::string("${") + *i + std::string("}");
		replacement_search_and_replace(replacement, &search_str, &repl_str);
	}
}

ShaderRegexOutcome ShaderRegexPattern::patch(std::string *asm_text, const ShaderRegexTemps *temp_regs, unsigned dcl_temps) const
{
	pcre2_match_data *match_data = nullptr;
	PCRE2_SIZE est_size, output_size;
	std::string replace_copy;
	PCRE2_UCHAR *buf = nullptr;
	ShaderRegexOutcome outcome = ShaderRegexOutcome::NoMatch;
	uint32_t options;
	int rc;

	static_assert(PCRE2_CODE_UNIT_WIDTH == 8, "Need to fix output buffer allocation for non-8bit pcre2");

	// We operate on a copy of the replace string so that future shaders
	// don't get our temporary register numbers:
	replace_copy = replace;
	substitute_temp_regs(replace_copy, temp_regs, dcl_temps);

	// TODO: Allow named capture groups from other patterns in the same
	// regex group to be substituted in, and provide some simple arithmetic
	// operators to e.g. allow a constant buffer byte offset to be divided
	// by 16 to get the constant buffer index and vice versa

	// At a minimum we want \n to be translated in the replace string,
	// which needs extended substitution processing to be enabled:
	options = PCRE2_SUBSTITUTE_EXTENDED;

	match_data = pcre2_match_data_create_from_pattern(regex.get(), nullptr);

	output_size = est_size = asm_text->length() + replace_copy.length() + 1024;
	buf = new PCRE2_UCHAR[output_size];
	rc = shader_regex_substitute(regex.get(),
			(PCRE2_SPTR)asm_text->c_str(), asm_text->length(),
			options | PCRE2_SUBSTITUTE_OVERFLOW_LENGTH,
			match_data,
			(PCRE2_SPTR)replace_copy.c_str(), replace_copy.length(),
			buf, &output_size);

	if (rc == PCRE2_ERROR_NOMEMORY) {
		LogWarning("  NOTICE: regex replace requires a %u byte buffer\n", (unsigned)output_size);
		LogWarning("  NOTICE: We underestimated by %u bytes and have to start over\n", (unsigned)(output_size - est_size));
		LogWarning("  NOTICE: What kind of crazy are you doing to get down this code path?\n");
		LogWarning("  NOTICE: You didn't inject a matrix inverse or two in assembly did you?\n");
		LogWarning("  NOTICE: Once more, with passion!\n");

		delete [] buf;
		buf = new PCRE2_UCHAR[output_size];

		rc = shader_regex_substitute(regex.get(),
				(PCRE2_SPTR)asm_text->c_str(), asm_text->length(),
				options, // No PCRE2_SUBSTITUTE_OVERFLOW_LENGTH this time
				match_data,
				(PCRE2_SPTR)replace_copy.c_str(), replace_copy.length(),
				buf, &output_size);
	}

	if (rc == 0)
		goto out_free;
	if (rc < 0) {
		log_pcre2_error_nonl(rc, "  WARNING: regex replace error");
		outcome = ShaderRegexOutcome::Error;
		goto out_free;
	}

	*asm_text = (char*)buf;
	outcome = ShaderRegexOutcome::Matched;

out_free:
	pcre2_match_data_free(match_data);
	delete [] buf;

	return outcome;
}

ShaderRegexOutcome ShaderRegexRule::apply_regex_patterns(std::string *asm_text, bool *patch) const
{
	ShaderRegexPatterns::const_iterator i;
	const ShaderRegexPattern *pattern;
	ShaderRegexOutcome outcome;
	unsigned dcl_temps = 0;

	// The rule matches by default so that if there are no patterns we can still apply the command list.
	// Patch defaults to false because we don't want to waste time re-assembling the shader if we didn't change it.
	*patch = false;

	if (!temp_regs.empty())
		dcl_temps = get_dcl_temps(asm_text);

	for (i = patterns.begin(); i != patterns.end(); i++) {
		pattern = &i->second;

		if (pattern->do_replace) {
			outcome = pattern->patch(asm_text, &temp_regs, dcl_temps);
			*patch = outcome == ShaderRegexOutcome::Matched;
		} else {
			outcome = pattern->matches(asm_text);
		}

		if (outcome != ShaderRegexOutcome::Matched) {
			*patch = false;
			return outcome;
		}
	}

	// Only update dcl_temps if we are patching:
	if (*patch && !temp_regs.empty())
		*patch = update_dcl_temps(asm_text, dcl_temps + temp_regs.size());

	// But we can update declarations even if we aren't doing a regex
	// replace in some cases, so long as the patterns all matched (e.g.
	// globally disable the driver stereo cb):
	if (!declarations.empty())
		*patch = insert_declarations(asm_text, &declarations) || *patch;

	return ShaderRegexOutcome::Matched;
}

void ShaderRegexGroup::link_command_lists_and_filter_index(UINT64 shader_hash)
{
	ShaderOverride *shader_override = nullptr;
	wstring ini_section, ini_line;
	CommandList::Commands::reverse_iterator i;

	// Only link the command lists if we have something in ours to link in,
	// because this will create ShaderOverride sections for shaders that
	// don't already have one, adding more work in the draw calls.

	if (command_list.noop() && post_command_list.noop() && filter_index == FLT_MAX)
		return;

	size_t override_count = G->shaders_d3d11.mShaderOverrideMap.size();
	shader_override = &G->shaders_d3d11.mShaderOverrideMap[shader_hash];
	if (G->shaders_d3d11.mShaderOverrideMap.size() != override_count)
		G->shaders_d3d11.shader_override_generation++;

	// Initialise the ShaderOverride's command lists if they aren't already:
	if (shader_override->command_list.ini_section.empty()) {
		ini_section = command_list.ini_section + L".Match";
		shader_override->command_list.ini_section = ini_section;
		shader_override->post_command_list.ini_section = ini_section;
		shader_override->post_command_list.post = true;
	}

	// Set the filter index for partner filtering:
	if (shader_override->filter_index == FLT_MAX)
		shader_override->filter_index = filter_index;

	// If we have previously linked a command list (on any matched shader)
	// we will reuse the link command here, after checking that this
	// matched shader has not already been linked. Avoids the command lists
	// growing endlessly and eventually killing performance.
	if (link) {
		for (i = shader_override->command_list.commands.rbegin();
		         i != shader_override->command_list.commands.rend(); i++) {
			if (*i == link)
				return;
		}
		shader_override->command_list.commands.push_back(link);
		if (post_link)
			shader_override->post_command_list.commands.push_back(post_link);
		return;
	} else if (post_link) {
		for (i = shader_override->post_command_list.commands.rbegin();
		         i != shader_override->post_command_list.commands.rend(); i++) {
			if (*i == post_link)
				return;
		}
		shader_override->post_command_list.commands.push_back(post_link);
		return;
	}

	// This is the first shader this pattern has matched. Create a new
	// RunLinkedCommandList command and link it up:
	ini_line = L"[" + command_list.ini_section + L".Match] run = linked command list";

	if (!command_list.noop())
		link = LinkCommandLists(&shader_override->command_list, &command_list, &ini_line);

	if (!post_command_list.noop())
		post_link = LinkCommandLists(&shader_override->post_command_list, &post_command_list, &ini_line);
}

bool unlink_shader_regex_command_lists_and_filter_index(UINT64 shader_hash)
{
	ShaderOverride *shader_override = nullptr;
	CommandList::Commands::iterator i, next;
	xxmi::RunLinkedCommandList *link;
	bool ret = false;

	auto shader_override_i = G->shaders_d3d11.mShaderOverrideMap.find(shader_hash);
	if (shader_override_i == G->shaders_d3d11.mShaderOverrideMap.end())
		return false;

	shader_override = &shader_override_i->second;

	for (i = shader_override->command_list.commands.begin(), next = i;
	    i != shader_override->command_list.commands.end(); i = next) {
		next++;
		link = dynamic_cast<xxmi::RunLinkedCommandList*>(i->get());
		if (link) {
			next = shader_override->command_list.commands.erase(i);
			ret = true;
		}
	}

	for (i = shader_override->post_command_list.commands.begin(), next = i;
	    i != shader_override->post_command_list.commands.end(); i = next) {
		next++;
		link = dynamic_cast<xxmi::RunLinkedCommandList*>(i->get());
		if (link) {
			next = shader_override->post_command_list.commands.erase(i);
			ret = true;
		}
	}

	if (shader_override->filter_index != shader_override->backup_filter_index) {
		shader_override->filter_index = shader_override->backup_filter_index;
		ret = true;
	}

	return ret;
}

bool get_shader_model_from_bytecode(const void* data, size_t size, std::string* out_model)
{
	if (!data || size < 32 || !out_model)
		return false;

	const uint8_t* buffer = static_cast<const uint8_t*>(data);

	// Validate DXBC header
	if (memcmp(buffer, "DXBC", 4) != 0)
		return false;

	const uint8_t* ptr = buffer + 4 + 16; // Skip FOURCC + hash

	// Read header fields
	if (ptr + 12 > buffer + size)
		return false;

	uint32_t one, totalSize, numChunks;
	memcpy(&one, ptr, 4); ptr += 4;
	memcpy(&totalSize, ptr, 4); ptr += 4;
	memcpy(&numChunks, ptr, 4); ptr += 4;

	if (numChunks == 0)
		return false;

	// Validate chunk table bounds
	if (ptr + numChunks * sizeof(uint32_t) > buffer + size)
		return false;

	const uint32_t* chunkOffsets = reinterpret_cast<const uint32_t*>(ptr);

	// Iterate chunks backwards (same as disassembler)
	for (int32_t i = (int32_t)numChunks - 1; i >= 0; --i)
	{
		uint32_t offset = chunkOffsets[i];

		if (offset + 12 > size)
			continue;

		const uint8_t* chunk = buffer + offset;

		// Look for shader code chunk
		if (memcmp(chunk, "SHEX", 4) != 0 && memcmp(chunk, "SHDR", 4) != 0)
			continue;

		// Version token is at +8
		uint32_t versionToken;
		memcpy(&versionToken, chunk + 8, 4);

		const uint32_t type = (versionToken >> 16) & 0xFFFF;
		const uint32_t major = (versionToken >> 4) & 0xF;
		const uint32_t minor = (versionToken >> 0) & 0xF;

		// Map the DXBC version token's type field to the stage table;
		// unknown types fall back to the table's "xx" row, as before:
		const char* prefix = xxmi::core::shader_stage_info_at(xxmi::core::shader_stage_from_dxbc_type(type)).model_prefix;

		char buf[16];
		snprintf(buf, sizeof(buf), "%s_%u_%u", prefix, major, minor);

		*out_model = buf;
		return true;
	}

	return false;
}

// Process groups that do not have patches to apply. Those can be handled without disassembly.
void link_shader_regex_groups_without_patterns(const wchar_t* shader_type, std::string* shader_model, UINT64 hash, bool* decompilation_required)
{
	ShaderRegexGroups::iterator i;
	vector<uint32_t> match_ids;
	vector<ShaderRegexGroup*> match_groups;
	uint32_t j;

	for (i = shader_regex_groups.begin(), j = 0; i != shader_regex_groups.end(); i++, j++) {
		ShaderRegexGroup* group = &i->second;

		// Skip group without matching shader model.
		if (!group->shader_models.count(*shader_model)) {
			continue;
		}

		// Skip group with patterns. Those ones need txt to match.
		if (!group->patterns.empty()) {
			if (decompilation_required)
				*decompilation_required = true;
			continue;
		}

		match_ids.push_back(j);
		match_groups.push_back(group);

		LogDebug("ShaderRegex (no pattern): %S %016I64x matches [%S]\n", shader_type, hash, group->ini_section.c_str());
	}

	// If no ShaderRegEx requires decompilation, link CommandLists and update shader cache here instead of `apply_shader_regex_groups`. 
	if (decompilation_required && !*decompilation_required) {
		// Enable CommandList sections execution for this group.
		for (ShaderRegexGroup* group : match_groups) {
			group->link_command_lists_and_filter_index(hash);
		}
		// We save the cache metadata even if we didn't match anything. That
		// way we can skip checking for a match next time when we know there
		// won't be any. This only saves the metadata - the caller will use
		// save_shader_regex_cache_bin to save the assembled binary.
		save_shader_regex_cache_meta(hash, shader_type, &match_ids, false, nullptr, nullptr);
	}
}

// Matches and patches asm_text with one rule, for both the groups and the snapshot of them.
// An Error outcome applies nothing, like NoMatch, but tells the caller not to cache the shader.
static ShaderRegexOutcome match_shader_regex_rule(const ShaderRegexRule &rule, std::string *asm_text, const std::string &shader_model,
		UINT64 hash, std::wstring *tagline, bool *patched)
{
	ShaderRegexOutcome outcome;
	bool patch;

	// Skip group without matching shader model.
	if (!rule.shader_models.count(shader_model))
		return ShaderRegexOutcome::NoMatch;

	// Match/patch only ShaderRegEx with Pattern.
	if (rule.patterns.empty())
		return ShaderRegexOutcome::Matched;

	// Run patch.
	outcome = rule.apply_regex_patterns(asm_text, &patch);
	if (outcome != ShaderRegexOutcome::Matched)
		return outcome;

	LogDebug("ShaderRegex: %s %016I64x matches [%S]\n", shader_model.c_str(), hash, rule.ini_section.c_str());
	*patched = *patched || patch;

	// Append section to patch sequence.
	if (patch && tagline)
		tagline->append(std::wstring(L"[") + rule.ini_section + std::wstring(L"]"));

	return ShaderRegexOutcome::Matched;
}

void log_shader_regex_not_cached(UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline)
{
	LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: patch not cached because of the parse errors\n", hash, shader_type, tagline.c_str());
}

void log_shader_regex_error_not_cached(UINT64 hash, const wchar_t *shader_type, const std::wstring &tagline)
{
	LogOverlayW(LOG_NOTICE, L"%016I64x-%ls %ls: shader not cached because a regex failed with an error\n", hash, shader_type, tagline.c_str());
}

void log_shader_regex_create_failed(UINT64 hash, const wchar_t *shader_type, HRESULT hr)
{
	LogOverlayW(LOG_WARNING, L"Creating ShaderRegex replacement failed for %016I64x-%ls (hr=0x%08x)\n", hash, shader_type, hr);
}

void save_shader_regex_outcome(UINT64 hash, const wchar_t *shader_type, bool had_error, vector<uint32_t> *match_ids,
		bool patched, std::string *asm_text, std::wstring *tagline)
{
	if (had_error)
		log_shader_regex_error_not_cached(hash, shader_type, *tagline);
	else
		save_shader_regex_cache_meta(hash, shader_type, match_ids, patched, asm_text, tagline);
}

bool apply_shader_regex_groups(std::string *asm_text, const wchar_t *shader_type, std::string *shader_model, UINT64 hash, std::wstring *tagline, bool cache_result, bool *had_error_out)
{
	ShaderRegexGroups::iterator i;
	ShaderRegexGroup *group;
	ShaderRegexOutcome outcome;
	bool patched = false;
	bool had_error = false;
	vector<uint32_t> match_ids;
	uint32_t j;

	for (i = shader_regex_groups.begin(), j = 0; i != shader_regex_groups.end(); i++, j++) {
		group = &i->second;

		outcome = match_shader_regex_rule(*group, asm_text, *shader_model, hash, tagline, &patched);
		record_shader_regex_outcome(&match_ids, &had_error, j, outcome);
		if (outcome != ShaderRegexOutcome::Matched)
			continue;

		// Enable CommandList sections execution for this group.
		group->link_command_lists_and_filter_index(hash);
	}

	if (had_error_out)
		*had_error_out = had_error;

	// We save the cache metadata even if we didn't match anything. That
	// way we can skip checking for a match next time when we know there
	// won't be any. This only saves the metadata - the caller will use
	// save_shader_regex_cache_bin to save the assembled binary.
	//
	// Skipped for the hunting/dump path, which works from its own disassembly of the original shader rather than this analysis.
	//
	// A regex error is no verdict: caching it would leave the shader unpatched on every later launch.
	if (cache_result)
		save_shader_regex_outcome(hash, shader_type, had_error, &match_ids, patched, asm_text, tagline);

	return patched;
}

ShaderRegexMatches match_shader_regex_rules(const ShaderRegexRules &rules, std::string *asm_text,
		const std::string &shader_model, UINT64 hash)
{
	ShaderRegexMatches matches;
	uint32_t j = 0;

	for (const ShaderRegexRule &rule : rules.groups) {
		record_shader_regex_outcome(&matches.match_ids, &matches.had_error, j,
				match_shader_regex_rule(rule, asm_text, shader_model, hash, &matches.tagline, &matches.patched));
		j++;
	}

	return matches;
}

void link_shader_regex_matches(const std::vector<uint32_t> &match_ids, UINT64 hash)
{
	for (uint32_t match_id : match_ids)
		shader_regex_group_index[match_id]->link_command_lists_and_filter_index(hash);
}

namespace {
	// Guarded by G->locks.mCriticalSection: readers hold it and a reload publishes under it.
	std::shared_ptr<const ShaderRegexRules> published_rules;
	uint64_t published_rules_serial = 0;
}

std::shared_ptr<const ShaderRegexRules> shader_regex_rules_snapshot()
{
	return published_rules;
}

void publish_shader_regex_rules()
{
	auto rules = std::make_shared<ShaderRegexRules>();

	rules->serial = ++published_rules_serial;
	rules->groups.reserve(shader_regex_groups.size());
	for (const auto &group : shader_regex_groups)
		rules->groups.push_back(group.second);

	published_rules = std::move(rules);
}
