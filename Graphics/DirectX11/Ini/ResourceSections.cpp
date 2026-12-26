#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/SectionParse.h"
#include "Script/Host/IniHost.h"
#include "Core/Sound/Sound.h"
#include "Platform/Windows/Sound/SoundEngine.h"
#include <algorithm>
#include <string>
#include <memory>
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include <vector>
#include <cwctype>
#include <map>
#include "Graphics/DirectX11/Ini/Sections.h"
#include "Core/Text.h"
#include "Graphics/DirectX11/util.h"
#include "Platform/Windows/Os/System.h"
#include <set>
#include <sstream>
#include <stdexcept>
#include <pcre2.h>
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include <cerrno>

// If this section was not in the main d3dx.ini,
// look for a file relative to the config it came from first,
// then try relative to the 3DMigoto directory:
static wstring resolve_section_filename(const wchar_t* section_name, const wchar_t* filename)
{
	wstring namespace_path;
	get_namespaced_section_path(section_name, &namespace_path);

	if (!namespace_path.empty()) {
		const wstring path = install_path({ namespace_path, filename });

		if (!xxmi::fits_path_buffer(path.size(), MAX_PATH))
			IniWarningW(L"Path is too long (%zu characters, the limit is %d), trying the DLL folder instead: %ls\n - [%ls]\n",
					path.size(), MAX_PATH - 1, path.c_str(), section_name);
		else if (GetFileAttributes(path.c_str()) != INVALID_FILE_ATTRIBUTES)
			return path;
	}

	wstring path = install_path({ filename });

	// The unresolved name makes the later load fail with its own warning:
	if (!check_path_length(path, L"resource file"))
		return filename;

	return path;
}

static CustomResource* ParseResourceSection(const wchar_t* section_name, const wchar_t* resource_id_suffix)
{
	const AccumulatedPhaseTimer::Slice slice(reload_sub_timers.resource_parse);
	const wstring resource_id = xxmi::ResourceSectionId(section_name, resource_id_suffix);

	// Empty Resource sections are valid (think of them as a sort of variable declaration),
	// so explicitly construct a CustomResource for each one.
	// Use the [] operator so the default constructor will be used:
	CustomResource* custom_resource = &customResources[resource_id];
	custom_resource->name = resource_id;
	custom_resource->pool_index = -2;

	xxmi::DxgiFormatCode runtime_format = static_cast<xxmi::DxgiFormatCode>(custom_resource->format);
	xxmi::ParseResourceSectionDesc(section_name, custom_resource->ini_desc, custom_resource->uav_counter,
		runtime_format,
		[](const wchar_t *section, const wchar_t *filename) {
			const AccumulatedPhaseTimer::Slice lookup_slice(reload_sub_timers.resource_file_lookup);
			return resolve_section_filename(section, filename);
		},
		[](wchar_t *option) { LogOverlayW(LOG_WARNING, L"WARNING: Unknown option: %s\n", option); },
		[](const std::string &message) { IniWarning("%s", message.c_str()); });
	custom_resource->format = static_cast<DXGI_FORMAT>(runtime_format);

	return custom_resource;
}

// A filter pool has one entry per filter, so a size and an expiration have nothing to act on.
static void ApplyFilterPoolOptions(CustomResourcePool* pool, int& pool_size, int expiration_timeout_frames)
{
	if (pool_size != 1)
		IniWarningW(L"pool_size is ignored for \"filter\" index type (one entry per filter).\n - [%ls]\n", pool->name.c_str());

	if (expiration_timeout_frames >= 0)
		IniWarningW(L"Pool expiration is not supported for \"filter\" index type.\n - [%ls]\n", pool->name.c_str());

	pool_size = 1;
	pool->expiration_timeout_frames = UINT32_MAX;
}

static CustomResourcePool* ParseResourcePoolSection(const wchar_t* section_name)
{
	const int requested_pool_size = GetIniInt(section_name, L"pool_size", 1, nullptr);

	if (requested_pool_size < 1)
		return nullptr;

	int pool_size = static_cast<int>(xxmi::core::limit_pool_size(requested_pool_size));
	if (pool_size < requested_pool_size)
		IniWarningW(L"pool_size %d is above the maximum %d, using the maximum.\n - [%ls]\n",
			requested_pool_size, pool_size, section_name);

	wstring pool_id = section_name;
	std::transform(pool_id.begin(), pool_id.end(), pool_id.begin(), ::towlower);

	CustomResourcePool* pool = &customResourcePools[pool_id];

	pool->name = pool_id;

	pool->index_type = GetIniEnumClass(section_name, L"pool_index_type", PoolIndexType::RING, nullptr, PoolIndexTypeNames);
	pool->lazy_initialization = GetIniBool(section_name, L"pool_lazy_initialization", true, nullptr);
	pool->element_type_switch_reset = GetIniBool(section_name, L"pool_element_type_switch_reset", true, nullptr);
	pool->allocate_slot_on_missing = GetIniBool(section_name, L"pool_allocate_slot_on_missing", false, nullptr);
	
	const int expiration_timeout_frames = GetIniInt(section_name, L"pool_expiration_timeout_frames", -1, nullptr);
	if (expiration_timeout_frames >= 0)
		pool->expiration_timeout_frames = static_cast<unsigned>(expiration_timeout_frames);
	pool->reset_expired_elements = GetIniBool(section_name, L"pool_expiration_reset_elements", true, nullptr);
	pool->read_refreshes_expiration = GetIniBool(section_name, L"pool_expiration_refresh_on_read", false, nullptr);

	if (pool->index_type == PoolIndexType::FILTER)
		ApplyFilterPoolOptions(pool, pool_size, expiration_timeout_frames);
	
	int spatial_radius = GetIniInt(section_name, L"pool_spatial_radius", 1, nullptr);
	if (spatial_radius < 1) {
		IniWarningW(L"Specified spatial radius \"%d\" is below minimum \"1\".\n - [%ls]\n", spatial_radius, pool->name.c_str());
		spatial_radius = 1;
	}
	pool->spatial_radius = spatial_radius;

	pool->resource_template = ParseResourceSection(section_name, L"template");

	pool->resource_template->pool = pool;
	pool->resource_template->pool_index = -1;

	bool persist_variables = GetIniBool(section_name, L"pool_persist_variables", false, nullptr);
	if (persist_variables && pool->index_type != PoolIndexType::RING) {
		persist_variables = false;
		IniWarningW(L"Pool variables persistence is not supported for \"%ls\" index type (\"ring\" index only feature).\n - [%ls]\n",
			lookup_enum_name(PoolIndexTypeNames, pool->index_type), pool->name.c_str());
	}

	pool->variable_template = std::make_unique<CommandListVariable> (
		pool_id + L"_template",
		GetIniFloat(section_name, L"pool_variable_default_value", 0, nullptr),
		persist_variables ? VariableFlags::PERSIST : VariableFlags::NONE
	);

	pool->Initialize(pool_size);

	return pool;
}

// A mod's buffers load as one group and its textures as another:
// the declaring ini (its namespace) plus whether the file becomes a buffer.
static wstring file_group_key(const wchar_t* section_name, const CustomResource* custom_resource)
{
	wstring ini_namespace;
	get_section_namespace(section_name, &ini_namespace);

	return ini_namespace + (custom_resource->IsBuffer() ? L"|buffer" : L"|texture");
}

// An ini value the audio engine would reject is clamped with a warning,
// not quietly: a sound at a speed nobody asked for is hard to explain.
static float GetClampedIniFloat(const wchar_t *section, const wchar_t *key,
		const float def, const xxmi::core::SoundRange range)
{
	const xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(
			GetIniFloat(section, key, def, nullptr), def, range.low, range.high);

	if (result.clamp == xxmi::core::SoundClamp::NOT_A_NUMBER)
		IniWarningW(L"  %ls is not a number, using %g\n", key, def);
	else if (result.clamp == xxmi::core::SoundClamp::CLAMPED)
		IniWarningW(L"  %ls must be between %g and %g\n", key, range.low, range.high);

	return result.value;
}

// A [Sound*] section names a file and how an ini wants it played.
// The file is resolved the same way a [Resource*] filename is:
// beside the ini that declared it first, then beside the dll.
static void ParseSoundSection(const wchar_t *section_name)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(section_name, L"filename", 0, setting, MAX_PATH)) {
		IniWarningW(L"[%ls] has no filename\n", section_name);
		return;
	}

	const wstring path = resolve_section_filename(section_name, setting);

	// volume and speed are both multipliers, speed on the sound's own rate,
	// so it is a pitch shift as well;
	// overlap decides whether a play starts a voice of its own,
	// or restarts the one the section owns:
	const float volume = GetClampedIniFloat(section_name, L"volume", 1.0f, xxmi::core::sound_volume_range);
	const float speed = GetClampedIniFloat(section_name, L"speed", 1.0f, xxmi::core::sound_speed_range);
	const xxmi::SoundPlayOptions options = xxmi::ParseSoundPlayOptions(section_name, WarnIniParser);

	SoundEngine::Declare(section_name, path, volume, speed, options.loop, options.overlap, options.stream);
}

void ParseSoundSections()
{
	SoundEngine::forget_sounds();

	const IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Sound"));
	const IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Sound"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		LogInfoW(L"[%s]\n", i->first.c_str());
		ParseSoundSection(i->first.c_str());
	}
}

void ParseResourceSections()
{
	// Edges point at entries of the maps cleared below:
	ClearDeferredBindFlags();
	customResourcePools.clear();
	customResources.clear();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Pool"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Pool"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		const wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		ParseResourcePoolSection(section_name.c_str());
	}

	lower = ini_sections.lower_bound(wstring(L"Resource"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Resource"));

	std::map<wstring, std::vector<CustomResource*>> file_groups;

	for (IniSections::iterator i = lower; i != upper; i++) {
		const wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		CustomResource *custom_resource = ParseResourceSection(section_name.c_str(), nullptr);
		if (G->resources.async_resource_load && !custom_resource->ini_desc.filename.empty())
			file_groups[file_group_key(section_name.c_str(), custom_resource)].push_back(custom_resource);
	}

	for (const auto &group : file_groups)
		group_custom_resource_reads(group.second);
}

void ParseFilterSections()
{
	resourceFilters.clear();

	xxmi::ParseFilterSections(ini_sections,
		[](const wstring &id) -> xxmi::FilterDesc & { return resourceFilters[id]; },
		[](const wstring &message) { LogInfoW(L"%ls", message.c_str()); }, WarnIniParser);
}

void ParseShaderOverrideSections()
{
	// Lock entire routine. This can be re-inited live.  These shaderoverrides
	// are unlikely to be changing much, but for consistency.
	//  We actually already lock the entire config reload, so this is redundant -DSS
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

	while (std::getline(tokens, token, sep)) {
		if (!token.empty())
			list.push_back(token);
	}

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
	std::transform(setting.begin(), setting.end(), setting.begin(),
			[](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
	regex_group->shader_models = vec_to_set(split_string(&setting, ' '));
	if (!std::ranges::all_of(regex_group->shader_models, xxmi::core::is_shader_model))
		IniWarningW(L"Unknown shader model in shader_model=%S, expected names like ps_5_0 with spaces between them\n - [%ls]\n", setting.c_str(), section_id->c_str());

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
	std::string aline, pattern;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		aline = to_utf8(entry->raw_line);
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
	// Log it after compilation so users can see what pcre2 settled on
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
	std::string aline;

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		aline = to_utf8(entry->raw_line);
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
	std::string aline;

	try {
		regex_pattern = &regex_group->patterns.at(*pattern_id);
	} catch (std::out_of_range) {
		IniWarningW(L"Missing corresponding pattern section\n - [%ls]\n", section_id->c_str());
		return false;
	}

	GetIniSection(&section, section_id->c_str());
	for (entry = section->begin(); entry < section->end(); entry++) {
		aline = to_utf8(entry->raw_line);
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

static ShaderRegexGroup* get_regex_group(const std::wstring *regex_id, bool allow_creation)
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
static void delete_regex_group(const std::wstring* regex_id)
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

// Namespaced sections may have a dot in the namespace,
// so the name is only split after the namespace text.
static std::vector<std::wstring> split_regex_section_name(const std::wstring *section_id)
{
	const size_t namespace_endpos = xxmi::get_section_namespace_endpos(ini_sections, section_id->c_str());
	const std::wstring section_prefix = section_id->substr(0, namespace_endpos);
	std::wstring section_suffix = section_id->substr(namespace_endpos);
	std::vector<std::wstring> subsection_names = split_string(&section_suffix, L'.');

	if (subsection_names.size())
		subsection_names[0] = section_prefix + subsection_names[0];
	else
		subsection_names.push_back(section_prefix);

	return subsection_names;
}

// Returns false when the subsection is unknown or fails to parse.
static bool parse_regex_subsection(const std::wstring *section_id, std::vector<std::wstring> &subsection_names, ShaderRegexGroup *regex_group)
{
	switch (subsection_names.size()) {
		case 1:
			return parse_shader_regex_section_main(section_id, regex_group);
		case 2:
			if (!_wcsicmp(subsection_names[1].c_str(), L"Pattern")) {
				// TODO: Allow multiple patterns per regex group,
				// but not before our custom substitution logic is implemented to allow named capture groups matched in one pattern to be substituted into another,
				// and ensure that identically named groups match in all patterns.
				//
				// Until then,
				// the user will just have to write longer regex patterns and substitutions to match everything they need in one go.
				return parse_shader_regex_section_pattern(section_id, &subsection_names[1], regex_group);
			}

			if (!_wcsicmp(subsection_names[1].c_str(), L"InsertDeclarations"))
				return parse_shader_regex_section_declarations(section_id, &subsection_names[1], regex_group);

			return false;
		case 3:
			return !_wcsnicmp(subsection_names[1].c_str(), L"Pattern", 7)
			    && !_wcsicmp(subsection_names[2].c_str(), L"Replace")
			    && parse_shader_regex_section_replace(section_id, &subsection_names[1], regex_group);
	}

	return false;
}

void ParseShaderRegexSections()
{
	IniSections::iterator lower, upper, i;
	const std::wstring *section_id;
	std::vector<std::wstring> subsection_names;
	ShaderRegexGroup *regex_group;
	ShaderRegexGroups::iterator j;
	uint32_t hash = 0;

	begin_shader_regex_compile_cache_reload();
	shader_regex_group_index.clear();
	shader_regex_groups.clear();

	// Hash any settings that may alter assembly or otherwise have an effect on ShaderRegex to invalidate the cache if these change:
	hash = crc32c_hw(hash, &G->shaders.disassemble_undecipherable_custom_data, sizeof(G->shaders.disassemble_undecipherable_custom_data));
	hash = crc32c_hw(hash, &G->shaders.patch_cb_offsets, sizeof(G->shaders.patch_cb_offsets));

	lower = ini_sections.lower_bound(wstring(L"ShaderRegex"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderRegex"));

	for (i = lower; i != upper; i++) {
		section_id = &i->first;
		LogInfo("[%S]\n", section_id->c_str());

		hash = hash_ini_section(hash, section_id);

		subsection_names = split_regex_section_name(section_id);
		regex_group = get_regex_group(&subsection_names[0], subsection_names.size() == 1);

		if (!regex_group)
			continue;

		if (parse_regex_subsection(section_id, subsection_names, regex_group))
			continue;

		// We delete the whole regex data structure if any of the subsections are not present,
		// or fail to parse or compile so that we don't end up applying an incomplete regex to any shaders.
		IniWarningW(L"Disabling entire shader regex group\n - [%ls]\n", subsection_names[0].c_str());
		delete_regex_group(&subsection_names[0]);
	}

	finish_shader_regex_compile_cache_reload();

	// When we load ShaderRegex metadata from the cache we need to look up the command lists and filter_index from the data structures.
	// The shader_regex_hash means we know the data structures should be identical to when the shader was first cached,
	// and since shader_regex_groups is sorted the order should be the same too.
	// Copy pointers to each of the groups to a vector,
	// so we can look them up directly without iterating over the map:
	shader_regex_hash = hash;
	LogInfo("ShaderRegex hash: %08x\n", shader_regex_hash);

	for (j = shader_regex_groups.begin(); j != shader_regex_groups.end(); j++)
		shader_regex_group_index.push_back(&j->second);

	// Background jobs match against this copy, never the groups above:
	publish_shader_regex_rules();
}

static const xxmi::TextureOverrideParsePolicy texture_override_parse_policy = {
	LogIniHostInfo, WarnIniParser,
	[](const wstring &message) { LogOverlayW(LOG_DIRE, L"%ls", message.c_str()); },
};

static void parse_texture_override_common(const wchar_t *id, TextureOverride *override, bool register_command_lists)
{
	{
		const AccumulatedPhaseTimer::Slice getters_slice(reload_sub_timers.texture_override_getters);
		xxmi::ParseTextureOverrideCommon(id, override, G->resources.allow_buffer_resize, texture_override_parse_policy);
	}

	const AccumulatedPhaseTimer::Slice command_list_slice(reload_sub_timers.texture_override_command_list);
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

static void warn_if_duplicate_texture_hash(const TextureOverride *override, uint32_t hash)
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

static void index_byte_width_override(const TextureOverride* override, uint32_t hash, map<uint32_t, int>& max_byte_width_map)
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

// The command lists of these sections are registered later by register_sorted_texture_overrides().
static void parse_hashed_texture_override(const wchar_t *id, const uint32_t hash, map<uint32_t, int> &max_byte_width_map)
{
	TextureOverride *override;

	{
		const AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);
		G->shaders_d3d11.mTextureOverrideMap[hash].emplace_back(); // C++ gotcha: invalidates pointers into the vector
		override = &G->shaders_d3d11.mTextureOverrideMap[hash].back();
		override->ini_section = id;
	}

	// Important that we do *not* register the command lists yet:
	parse_texture_override_common(id, override, false);

	{
		const AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_register);

		// Warn if same hash is used two or more times in sections that do not have a draw context match or match_priority:
		warn_if_duplicate_texture_hash(override, hash);

		// Record the largest `override_byte_width` value for the hash.
		if (override->override_byte_width != -1) {
			index_byte_width_override(override, hash, max_byte_width_map);
		}
	}
}

static void register_sorted_texture_overrides()
{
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
		// Might be worthwhile considering changing the data structure to hold pointers,
		// so it can rearrange the pointers however it likes without changing the TextureOverrides they point to,
		// similar to how the CommandList data structures work.
		for (TextureOverride &to : tolkv.second) {
			registered_command_lists.push_back(&to.command_list);
			registered_command_lists.push_back(&to.post_command_list);
		}
	}
}

void ParseTextureOverrideSections()
{
	IniSections::iterator lower, upper, i;
	const wchar_t *id;
	uint64_t full_hash;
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
			const AccumulatedPhaseTimer::Slice slice(reload_sub_timers.texture_override_hash);
			full_hash = GetIniHash(id, L"Hash", 0, &found);
			hash = static_cast<uint32_t>(full_hash);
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

		if (full_hash != hash)
			IniWarningW(L"hash=%llx has more than 8 digits, only %08x is used\n - [%ls]\n", full_hash, hash, id);

		if (has_fuzzy_match_keys)
			IniWarningW(L"Cannot use hash= and match options together!\n - [%ls]\n", id);

		parse_hashed_texture_override(id, hash, max_byte_width_map);
	}

	const AccumulatedPhaseTimer::Slice finish_slice(reload_sub_timers.texture_override_finish);

	// Apply the largest per-hash buffer size overridesto all relevant TextureOverride sections.
	update_byte_width_overrides(max_byte_width_map);

	register_sorted_texture_overrides();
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
		const uint32_t hash = pair.first;
		TextureOverrideList& list = pair.second;

		for (TextureOverride& ov : list)
		{
			std::vector<uint32_t> values;

			if (ov.match_index_count.exact_values(values)) {
				for (const uint32_t value : values)
					G->shaders_d3d11.mTextureOverrideDrawIndexMap[value].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}

			if (ov.match_vertex_count.exact_values(values)) {
				for (const uint32_t value : values)
					G->shaders_d3d11.mTextureOverrideDrawVertexMap[value].emplace_back(TextureOverrideFuzzyMatch{ hash, const_cast<TextureOverride*>(&ov) });
				continue;
			}
		}
	}
}
