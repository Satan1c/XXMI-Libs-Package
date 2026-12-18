#include "IniHandler.h"
#include "../../Script/Ini/IniParser.h"
#include "../../Script/Ini/IniProgram.h"
#include "../../Script/Ini/IniSettings.h"
#include "../../Script/Ini/IniSectionRules.h"
#include "../../Script/Ini/IniIncludes.h"
#include "../../Script/Ini/IniExpressions.h"
#include "../../Script/Ini/IncludeGlob.h"
#include "../../Script/Ini/Utf8Bom.h"
#include "../../Platform/Windows/Os/TextFile.h"
#include "../../Platform/Windows/Os/DirectoryEntries.h"
#include "../../Platform/Windows/Os/TextEncoding.h"
#include "../../Script/Ini/ShaderOverrideParse.h"
#include "../../Script/Ini/TextureOverrideParse.h"
#include "../../Script/Ini/FilterSectionParse.h"
#include "../../Script/Ini/ResourceDataParse.h"
#include "../../Script/Ini/ResourceSectionParse.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "../../Script/Expressions/IndexedIniParamText.h"
#include "../../Script/Commands/AssignmentParse.h"
#include "../../Script/Commands/CommandRegistry.h"
#include "../../Script/Commands/ExpressionParse.h"
#include "../../Script/Commands/FlowControlParse.h"
#include "../../Script/Commands/ResourceDirectiveParse.h"
#include "../../Script/Host/IniHost.h"
#include "Commands/D3D11CommandFactory.h"
#include "Commands/D3D11ParseEnvironment.h"
#include "../../Core/BindHazardBarrier.h"
#include "../../Core/CacheReadTypes.h"
#include "../../Core/Sound/SoundValues.h"

#include <algorithm>
#include <iterator>
#include <string>
#include <strsafe.h>
#include <share.h>
#include <cerrno>
#include <fstream>
#include <sstream>
#include <system_error>
#include <memory>
#include <optional>
#include <pcre2.h>

#include "Core/Logging/log.h"
#include "globals.h"
#include "Commands/Override.h"
#include "Commands/CommandList.h"
#include "Commands/BindHazards.h"
#include "Commands/PartitionedListGates.h"
#include "D3D11DispatchDevice.h"
#include "Diagnostics/Hunting.h"
#include "../../Platform/Windows/Sound/SoundEngine.h"
#include "Shaders/ShaderRegex.h"
#include "Shaders/ShaderFixesIndex.h"
#include "Shaders/ShaderBytecodeRecord.h"
#include "Shaders/BlobStore.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../../Platform/Windows/Os/cursor.h"
#include <chrono>

#include "vector"
#include <locale>
#include <cmath>
#include <limits>
#include <cwctype>
#include <cassert>

#define INI_FILENAME L"d3dx.ini"

using xxmi::WStringInsensitiveLess;
using xxmi::IniLine;
using xxmi::IniSection;
using xxmi::IniSections;
using xxmi::IniSectionSet;
using xxmi::IniSectionMap;
using xxmi::prefix_upper_bound;
using xxmi::IsCommandListSection;

IniSections ini_sections;
std::unordered_set<wstring> recursive_includes;

// We now emit a single warning tone after the config file is [re]loaded to get
// the shaderhackers attention if something needs to be addressed, since their
// eyes may be focussed elsewhere and may miss the notification message[s].
static bool ini_warned = false;
#define IniWarning(fmt, ...) do { \
	ini_warned = true; \
	LogOverlay(LOG_WARNING, fmt, __VA_ARGS__); \
} while (0)
#define IniWarningW(fmt, ...) do { \
	ini_warned = true; \
	LogOverlayW(LOG_WARNING, fmt, __VA_ARGS__); \
} while (0)
#define IniWarningBeep() do { \
	ini_warned = true; \
} while (0)

static void emit_ini_warning_tone()
{
	if (!ini_warned)
		return;
	ini_warned = false;
	if (G->config.gShowWarnings)
		BeepFailure();
}

static bool get_namespaced_section_path(const wchar_t *section, wstring *ret)
{
	return xxmi::get_namespaced_section_path(&ini_sections, section, ret);
}

static void WarnIniParser(const std::wstring &message)
{
	IniWarningW(L"%ls", message.c_str());
}

static bool check_include_condition(wstring *value, const wstring *ini_namespace)
{
	return xxmi::CheckIncludeCondition(xxmi::d3d11::GetD3D11ParseEnvironment(), *value, *ini_namespace,
		[](const wstring &message) { LogInfo("%S", message.c_str()); }, WarnIniParser);
}

static bool ParseIniPreamble(wstring *wline, wstring *ini_namespace)
{
	return xxmi::ParseIniPreamble(wline, ini_namespace, check_include_condition,
		[](const wstring &message) { LogInfo("%S", message.c_str()); }, WarnIniParser);
}

static const xxmi::IniParsePolicy ini_parse_policy = {
	xxmi::get_namespaced_section_name,
	xxmi::IsCommandListSection,
	xxmi::IsRegularSection,
	xxmi::DoesSectionAllowLinesWithoutEquals,
	xxmi::whitelisted_duplicate_key,
	ParseIniPreamble,
	WarnIniParser,
};

static void RegisterIniHostPolicy();

static void ParseIniExcerpt(const wchar_t *excerpt)
{
	RegisterIniHostPolicy();

	std::wistringstream stream(excerpt);

	xxmi::ParseIniStream(ini_sections, stream, nullptr, ini_parse_policy);
}

// Parse the ini file into data structures. We used to use the
// GetPrivateProfile family of Windows API calls to parse the ini file, but
// they have the disadvantage that they open and parse the whole ini file every
// time they are called, which can lead to lengthy ini files taking a long time
// to parse (e.g. Dreamfall Chapters takes around 1 minute 45). By reading the
// ini file once we can drastically reduce that time.
//
// I considered using a third party library to provide this, but eventually
// decided against it - ini files are relatively simple and easy to parse
// ourselves, and we don't strictly adhere to the ini spec since we allow for
// repeated keys and lines without equals signs, and the order of lines is
// important in some sections. We could rely on the Windows APIs to provide
// these guarantees because Microsoft is highly unlikely to change their
// behaviour, but the same cannot be said of a third party library. Therefore,
// let's just do it ourselves to be sure it meets our requirements.
//
// NOTE: If adding any debugging / logging into this routine and expect to see
// it, make sure you delay calling it until after the log file has been opened!
static void ParseNamespacedIniFile(const wchar_t *ini, const wstring *ini_namespace)
{
	string bytes;
	if (!ReadIniFileBytes(ini, &bytes)) {
		LogOverlay(LOG_WARNING, "  Error opening %S\n", ini);
		return;
	}

	const char *start = bytes.data() + xxmi::Utf8BomLength(bytes);
	std::wistringstream stream(utf8_to_wstring(start, bytes.data() + bytes.size()));
	xxmi::ParseIniStream(ini_sections, stream, ini_namespace, ini_parse_policy);
}

static void ParseIniFile(const wchar_t *ini)
{
	// Every load and reload parses through here, before any settings getter runs.
	RegisterIniHostPolicy();

	ini_sections.clear();

	return ParseNamespacedIniFile(ini, nullptr);
}

static void InsertBuiltInIniSections()
{
	static const wchar_t text[] =
		L"[BuiltInCustomShaderDisableScissorClipping]\n"
		L"scissor_enable = false\n"
		L"rasterizer_state_merge = true\n"
		L"draw = from_caller\n"
		L"handling = skip\n"

		L"[BuiltInCustomShaderEnableScissorClipping]\n"
		L"scissor_enable = true\n"
		L"rasterizer_state_merge = true\n"
		L"draw = from_caller\n"
		L"handling = skip\n"

		L"[BuiltInCommandListUnbindAllRenderTargets]\n"
		L"o0 = null\n"
		L"o1 = null\n"
		L"o2 = null\n"
		L"o3 = null\n"
		L"o4 = null\n"
		L"o5 = null\n"
		L"o6 = null\n"
		L"o7 = null\n"
		L"oD = null\n"
	;

	ParseIniExcerpt(text);
}

// Reset when a config load starts and logged when it ends,
// so each reload reports its own sub-phases.
struct ReloadSubPhaseTimers {
	AccumulatedPhaseTimer include_find_calls{"include find calls", "calls"};
	AccumulatedPhaseTimer include_exclude_match{"include exclude matching", "entries"};
	AccumulatedPhaseTimer resource_file_lookup{"Resource file lookup", "files"};
	AccumulatedPhaseTimer resource_parse{"Resource parse excluding file lookup", "sections"};
	AccumulatedPhaseTimer texture_override_hash{"TextureOverride hash and fuzzy key check", "calls"};
	AccumulatedPhaseTimer texture_override_getters{"TextureOverride common getters", "calls"};
	AccumulatedPhaseTimer texture_override_command_list{"TextureOverride command list", "calls"};
	AccumulatedPhaseTimer texture_override_register{"TextureOverride registration", "calls"};
	AccumulatedPhaseTimer texture_override_finish{"TextureOverride sort and register lists", "calls"};
	AccumulatedPhaseTimer command_list_parse{"command list parse", "lists"};
	AccumulatedPhaseTimer command_list_compile{"command list parser chain", "lists"};

	void Log()
	{
		resource_parse.Exclude(resource_file_lookup);

		include_find_calls.Log();
		include_exclude_match.Log();
		resource_file_lookup.Log();
		resource_parse.Log();
		texture_override_hash.Log();
		texture_override_getters.Log();
		texture_override_command_list.Log();
		texture_override_register.Log();
		texture_override_finish.Log();
		command_list_parse.Log();
		command_list_compile.Log();
	}
};

static ReloadSubPhaseTimers reload_sub_timers;

static bool ReadIncludeDirectory(const wchar_t *migoto_path, const wstring &rel_path,
		const vector<pcre2_code*> &exclude, AccumulatedPhaseTimer &walk_timer, xxmi::IniDirectoryEntries &entries)
{
	const wstring search_path = wstring(migoto_path) + rel_path + L"\\*";
	LogInfo("    Searching \"%S\"\n", search_path.c_str());

	AccumulatedPhaseTimer::Slice walk_slice(walk_timer);
	xxmi::ExcludeMatchData match_data(exclude);

	const bool found = EnumerateDirectoryEntries(search_path, reload_sub_timers.include_find_calls,
		[&](const wchar_t *filename, bool directory) {
			bool excluded;
			{
				AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_exclude_match);
				excluded = match_data.Matches(to_utf8(filename), exclude);
			}
			if (excluded) {
				LogInfo("    Excluding \"%S\"\n", filename);
				return;
			}

			if (!entries.AddEntry(filename, directory))
				LogDebug("    Not a directory or ini file: \"%S\"\n", filename);
		});
	if (!found)
		LogInfo("    Recursive include path \"%S\" not found\n", search_path.c_str());

	return found;
}

static void ParseIniFilesRecursive(wchar_t *migoto_path, const wstring &rel_path, vector<pcre2_code*> &exclude,
		AccumulatedPhaseTimer &walk_timer)
{
	xxmi::WalkIncludedIniFiles(rel_path,
		[&](const wstring &path, xxmi::IniDirectoryEntries &entries) {
			return ReadIncludeDirectory(migoto_path, path, exclude, walk_timer, entries);
		},
		[&](const wstring &ini_namespace) {
			const wstring ini_path = wstring(migoto_path) + ini_namespace;
			LogInfo("    Processing \"%S\"\n", ini_path.c_str());
			ParseNamespacedIniFile(ini_path.c_str(), &ini_namespace);
		});
}

const std::wstring& GetIniSectionNamespace(const wchar_t* section)
{
	auto it = ini_sections.find(section);

	if (it != ini_sections.end() && !it->second.ini_namespace.empty())
		return it->second.ini_namespace;

	return G->config.gDefaultNamespace;
}

const std::wstring& GetIniNamespace(const wchar_t* section, const wstring* override)
{
	return override ? *override : GetIniSectionNamespace(section);
}

bool ParseFloatValue(const wchar_t* section, const wchar_t* key, const wstring& val, float& out, bool warn = true, const wstring* ini_namespace_override = nullptr)
{
	return xxmi::ParseIniFloat(xxmi::d3d11::GetD3D11ParseEnvironment(), GetIniNamespace(section, ini_namespace_override),
		section, key, val, out, warn, WarnIniParser);
}

inline void LogIniFloat(const wchar_t* key, float value)
{
	LogInfoW(L"  %ls=%f\n", key, value);
}

inline void LogIniInt(const wchar_t* key, int value)
{
	LogInfoW(L"  %ls=%d\n", key, value);
}

inline void LogIniBool(const wchar_t* key, bool value)
{
	LogInfoW(L"  %ls=%d\n", key, value ? 1 : 0);
}

static void WarnIniHost(const std::wstring& message)
{
	IniWarningW(L"%ls", message.c_str());
}

static const std::wstring* IniHostSectionNamespace(const wchar_t* section)
{
	return &GetIniSectionNamespace(section);
}

static bool EvaluateIniHostExpression(const wchar_t* section, const wchar_t* key,
		const std::wstring& value, const std::wstring& raw,
		const wchar_t* type_name, bool warn,
		bool& warned, bool& parsed, float& out)
{
	return xxmi::EvaluateIniExpression(xxmi::d3d11::GetD3D11ParseEnvironment(), GetIniNamespace(section, nullptr),
		section, key, value, raw, type_name, warn, warned, parsed, out, WarnIniParser);
}

static void DebugIniHost(const std::wstring& message)
{
	LogDebugW(L"%ls", message.c_str());
}

static void LogIniHostInfo(const std::wstring& message)
{
	LogInfo("%S", message.c_str());
}

static void LogIniHostNarrowSetting(std::wstring_view key, const std::string &value)
{
	LogInfo("  %.*S=%s\n", (int)key.size(), key.data(), value.c_str());
}

static void WarnIniHostNarrowValue(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	IniWarningW(L"%ls%S%ls", prefix.c_str(), value.c_str(), suffix.c_str());
}

static void FatalIniHost()
{
	DoubleBeepExit();
}

static const xxmi::host::IniHostPolicy ini_host_policy = {
	EvaluateIniHostExpression,
	WarnIniHost,
	DebugIniHost,
	LogIniInt,
	LogIniBool,
	LogIniFloat,
	IniHostSectionNamespace,
	LogIniHostInfo,
	FatalIniHost,
	LogIniHostNarrowSetting,
	WarnIniHostNarrowValue,
};

static void RegisterIniHostPolicy()
{
	xxmi::host::SetIniHostPolicy(ini_host_policy);
	xxmi::SetIniSettingsSections(ini_sections);
}

static void GetUserConfigPath(const wchar_t *migoto_path)
{
	std::string tmp;
	wstring rel_path;

	GetIniString(L"Include", L"user_config", L"d3dx_user.ini", &tmp);
	rel_path = wstring(tmp.begin(), tmp.end()); // TODO: Sort out wide character mess
	if (tmp[1] != ':' && tmp[0] != '\\')
		G->config.user_config = wstring(migoto_path) + rel_path;
	else
		G->config.user_config = rel_path;
}

static void ParseIncludedIniFiles()
{
	wchar_t migoto_path[MAX_PATH];
	vector<pcre2_code*> exclude;
	AccumulatedPhaseTimer walk_timer("directory walk", "directories");

	recursive_includes.clear();

	GetModuleFileName(migoto_handle, migoto_path, MAX_PATH);
	wcsrchr(migoto_path, L'\\')[1] = 0;

	// Grab the user_config path before the below code removes it from the
	// ini_sections data structure:
	GetUserConfigPath(migoto_path);

	// Do this before removing [Include] from ini_sections. TODO: Allow
	// recursively included files to modify the exclude mid-recursion:
	exclude = xxmi::globbing_vector_to_regex(GetIniStringMultipleKeys(L"Include", L"exclude_recursive"),
		[](const wstring &message) { LogInfo("%S", message.c_str()); });

	xxmi::ParseIncludedIniFiles(ini_sections,
		[&](const wstring &rel_path) {
			const wstring ini_path = wstring(migoto_path) + rel_path;
			ParseNamespacedIniFile(ini_path.c_str(), &rel_path);
		},
		[&](const wstring &rel_path) {
			ParseIniFilesRecursive(migoto_path, rel_path, exclude, walk_timer);
		},
		[](const wstring &message) { LogInfo("%S", message.c_str()); }, WarnIniParser);

	xxmi::free_globbing_vector(exclude);
	walk_timer.Log();
}

static void ParsePersistentSettings()
{
	const DWORD attrib = GetFileAttributes(G->config.user_config.c_str());
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;
	ParseNamespacedIniFile(G->config.user_config.c_str(), &G->config.user_config);
}

bool starts_with_any(const std::wstring& str, const std::unordered_set<std::wstring>& prefixes)
{
	return std::any_of(prefixes.begin(), prefixes.end(),
		[&](const std::wstring& prefix) {
			return str.compare(0, prefix.size(), prefix) == 0;
		});
}

static void RegisterPresetKeyBindings()
{
	KeyOverrideType type;
	shared_ptr<InputListener> preset;
	int delay, release_delay;
	IniSections::iterator lower, upper, i;
	vector<wstring> keys;
	vector<wstring> back;

	lower = ini_sections.lower_bound(wstring(L"Key"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Key"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();
		shared_ptr<KeyOverrideCycle> cycle_preset;
		shared_ptr<KeyOverride> key_preset;

		LogInfo("[%S]\n", id);

		keys = GetIniStringMultipleKeys(id, L"Key");
		back = GetIniStringMultipleKeys(id, L"Back");
		if (keys.empty() && back.empty()) {
			IniWarningW(L"Missing Key=\n - [%ls]\n", id);
			continue;
		}

		type = GetIniEnumClass(id, L"type", KeyOverrideType::ACTIVATE, nullptr, KeyOverrideTypeNames);

		delay = GetIniInt(id, L"delay", 0, nullptr);
		release_delay = GetIniInt(id, L"release_delay", 0, nullptr);

		// Only keys declared by INIs from "recursive_includes" paths should be disabled by "input_disable_mode = mods".
		const bool is_mod = starts_with_any(i->second.ini_path.empty() ? i->second.ini_namespace : i->second.ini_path, recursive_includes);
		const InputDisableScope input_disable_scope = is_mod ? InputDisableScope::MODS : InputDisableScope::ALL;

		if (type == KeyOverrideType::CYCLE) {
			cycle_preset = make_shared<KeyOverrideCycle>();
			shared_ptr<KeyOverrideCycleBack> cycle_back = make_shared<KeyOverrideCycleBack>(cycle_preset);
			preset = cycle_preset;
			for (wstring key : back)
				RegisterKeyBinding(L"Back", key.c_str(), cycle_back, 0, delay, release_delay, input_disable_scope);
		} else {
			key_preset = make_shared<KeyOverride>(type);
			preset = key_preset;
		}

		if (cycle_preset)
			ParseKeyOverrideCycleSection(*cycle_preset, id);
		else
			ParseOverrideSection(*key_preset, id);

		for (wstring key : keys)
			RegisterKeyBinding(L"Key", key.c_str(), preset, 0, delay, release_delay, input_disable_scope);
	}
}

static void EnumeratePresetOverrideSections()
{
	wstring preset_id;
	IniSections::iterator lower, upper, i;

	presetOverrides.clear();

	lower = ini_sections.lower_bound(wstring(L"Preset"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Preset"));

	for (i = lower; i != upper; i++) {
		const wchar_t *id = i->first.c_str();

		// Convert to lower case
		preset_id = id;
		std::transform(preset_id.begin(), preset_id.end(), preset_id.begin(), ::towlower);

		// Construct a preset in the global list:
		presetOverrides[preset_id];
	}
}

static void ParsePresetOverrideSections()
{
	PresetOverrideMap::iterator i;
	PresetOverride *preset;

	for (i = begin(presetOverrides); i != end(presetOverrides); i++) {
		const wchar_t *id = i->first.c_str();
		preset = &i->second;

		LogInfo("[%S]\n", id);

		// Read parameters from ini
		ParseOverrideSection(*preset, id);
		preset->unique_triggers_required = GetIniInt(id, L"unique_triggers_required", 0, nullptr);
	}
}

static void ParseUavCounterKey(const wchar_t* section_name, CustomResource* custom_resource)
{
	int value = GetIniInt(section_name, L"uav_counter", -1, nullptr);

	if (!xxmi::ParseUavCounter(value, &custom_resource->uav_counter))
		IniWarningW(L"Invalid uav_counter: %d (use 0 or more, or -1 to leave the count alone)\n - [%ls]\n", value, section_name);
}

// If this section was not in the main d3dx.ini,
// look for a file relative to the config it came from first,
// then try relative to the 3DMigoto directory:
static wstring resolve_section_filename(const wchar_t* section_name, const wchar_t* filename)
{
	wstring namespace_path;
	get_namespaced_section_path(section_name, &namespace_path);

	bool found = false;
	wchar_t path[MAX_PATH];

	if (!namespace_path.empty()) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, namespace_path.c_str());
		wcscat(path, filename);

		if (GetFileAttributes(path) != INVALID_FILE_ATTRIBUTES)
			found = true;
	}

	if (!found) {
		GetModuleFileName(migoto_handle, path, MAX_PATH);
		wcsrchr(path, L'\\')[1] = 0;
		wcscat(path, filename);
	}

	return path;
}

static CustomResource* ParseResourceSection(const wchar_t* section_name, const wchar_t* resource_id_suffix)
{
	AccumulatedPhaseTimer::Slice slice(reload_sub_timers.resource_parse);
	const wstring resource_id = xxmi::ResourceSectionId(section_name, resource_id_suffix);

	// Empty Resource sections still declare a resource, even with no data or filename.
	CustomResource *custom_resource = &customResources[resource_id];
	custom_resource->name = resource_id;
	custom_resource->pool_index = -2;

	xxmi::DxgiFormatCode runtime_format = static_cast<xxmi::DxgiFormatCode>(custom_resource->format);
	xxmi::ParseResourceSectionDesc(section_name, custom_resource->ini_desc, custom_resource->uav_counter,
		runtime_format,
		[](const wchar_t *section, const wchar_t *filename) {
			AccumulatedPhaseTimer::Slice lookup_slice(reload_sub_timers.resource_file_lookup);
			return resolve_section_filename(section, filename);
		},
		[](wchar_t *option) { LogOverlayW(LOG_WARNING, L"WARNING: Unknown option: %s\n", option); },
		[](const std::string &message) { IniWarning("%s", message.c_str()); });
	custom_resource->format = static_cast<DXGI_FORMAT>(runtime_format);

	return custom_resource;
}

static CustomResourcePool* ParseResourcePoolSection(const wchar_t* section_name)
{
	int pool_size = GetIniInt(section_name, L"pool_size", 1, nullptr);

	if (pool_size < 1)
		return nullptr;

	wstring pool_id = section_name;
	std::transform(pool_id.begin(), pool_id.end(), pool_id.begin(), ::towlower);

	CustomResourcePool* pool = &customResourcePools[pool_id];

	pool->name = pool_id;

	pool->index_type = GetIniEnumClass(section_name, L"pool_index_type", PoolIndexType::RING, nullptr, PoolIndexTypeNames);
	pool->lazy_initialization = GetIniBool(section_name, L"pool_lazy_initialization", true, nullptr);
	pool->element_type_switch_reset = GetIniBool(section_name, L"pool_element_type_switch_reset", true, nullptr);
	pool->allocate_slot_on_missing = GetIniBool(section_name, L"pool_allocate_slot_on_missing", false, nullptr);
	
	int expiration_timeout_frames = GetIniInt(section_name, L"pool_expiration_timeout_frames", -1, nullptr);
	if (expiration_timeout_frames >= 0)
		pool->expiration_timeout_frames = (unsigned)expiration_timeout_frames;
	pool->reset_expired_elements = GetIniBool(section_name, L"pool_expiration_reset_elements", true, nullptr);
	pool->read_refreshes_expiration = GetIniBool(section_name, L"pool_expiration_refresh_on_read", false, nullptr);
	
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

// An ini value the audio engine would reject is clamped with a warning,
// not quietly: a sound at a speed nobody asked for is hard to explain.
static float GetClampedIniFloat(const wchar_t *section, const wchar_t *key,
		float def, float low, float high)
{
	xxmi::core::ClampedSoundValue result = xxmi::core::clamp_sound_value(
			GetIniFloat(section, key, def, nullptr), def, low, high);

	if (result.clamp == xxmi::core::SoundClamp::NOT_A_NUMBER)
		IniWarningW(L"  %ls is not a number, using %g\n", key, def);
	else if (result.clamp == xxmi::core::SoundClamp::CLAMPED)
		IniWarningW(L"  %ls must be between %g and %g\n", key, low, high);

	return result.value;
}

// A [Sound*] section names a wav and how an ini wants it played.
// The file is resolved the same way a [Resource*] filename is:
// beside the ini that declared it first, then beside the dll.
static void ParseSoundSection(const wchar_t *section_name)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(section_name, L"filename", 0, setting, MAX_PATH)) {
		IniWarningW(L"[%ls] has no filename\n", section_name);
		return;
	}

	wstring path = resolve_section_filename(section_name, setting);

	// volume and speed are both multipliers, speed on the sound's own rate,
	// so it is a pitch shift as well;
	// overlap decides whether a play starts a voice of its own,
	// or restarts the one the section owns:
	float volume = GetClampedIniFloat(section_name, L"volume", 1.0f, 0.0f, SoundEngine::max_volume);
	float speed = GetClampedIniFloat(section_name, L"speed", 1.0f,
			SoundEngine::min_speed, SoundEngine::max_speed);
	bool loop = GetIniBool(section_name, L"loop", false, nullptr);
	bool overlap = GetIniBool(section_name, L"overlap", false, nullptr);

	SoundEngine::Declare(section_name, path, volume, speed, loop, overlap);
}

static void ParseSoundSections()
{
	SoundEngine::forget_sounds();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Sound"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Sound"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		LogInfoW(L"[%s]\n", i->first.c_str());
		ParseSoundSection(i->first.c_str());
	}
}

// A mod's buffers load as one group and its textures as another:
// the declaring ini (its namespace) plus whether the file becomes a buffer.
static wstring file_group_key(const wchar_t* section_name, const CustomResource* custom_resource)
{
	wstring ini_namespace;
	get_section_namespace(section_name, &ini_namespace);

	return ini_namespace + (custom_resource->IsBuffer() ? L"|buffer" : L"|texture");
}

static void ParseResourceSections()
{
	// Edges point at entries of the maps cleared below:
	ClearDeferredBindFlags();
	customResourcePools.clear();
	customResources.clear();

	IniSections::iterator lower = ini_sections.lower_bound(wstring(L"Pool"));
	IniSections::iterator upper = prefix_upper_bound(ini_sections, wstring(L"Pool"));

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		ParseResourcePoolSection(section_name.c_str());
	}

	lower = ini_sections.lower_bound(wstring(L"Resource"));
	upper = prefix_upper_bound(ini_sections, wstring(L"Resource"));

	std::map<wstring, std::vector<CustomResource*>> file_groups;

	for (IniSections::iterator i = lower; i != upper; i++) {
		wstring section_name = i->first;

		LogInfoW(L"[%s]\n", section_name.c_str());

		CustomResource *custom_resource = ParseResourceSection(section_name.c_str(), nullptr);
		if (G->resources.async_resource_load && !custom_resource->ini_desc.filename.empty())
			file_groups[file_group_key(section_name.c_str(), custom_resource)].push_back(custom_resource);
	}

	for (const auto &group : file_groups)
		group_custom_resource_reads(group.second);
}

static void ParseFilterSections()
{
	resourceFilters.clear();

	xxmi::ParseFilterSections(ini_sections,
		[](const wstring &id) -> xxmi::FilterDesc & { return resourceFilters[id]; },
		[](const wstring &message) { LogInfoW(L"%ls", message.c_str()); }, WarnIniParser);
}

static bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, wstring *rhs, wstring *raw_line,
		CommandList *command_list,
		CommandList *explicit_command_list,
		CommandList *pre_command_list,
		CommandList *post_command_list,
		const wstring *ini_namespace)
{
	using xxmi::IniCommandLine;
	static constexpr xxmi::CommandParser parsers[] = {
		// An invalid compound line is already reported:
		// the plain parsers would take its key "$x +" for "$x".
		[](const IniCommandLine &line) {
			return xxmi::ParseCompoundAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.name_space, *line.environment, *line.factory) != xxmi::CompoundAssignmentResult::NOT_COMPOUND;
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseVariableAssignment(line.section, line.key, line.value, line.raw,
					line.destination, line.pre, line.name_space, *line.environment);
		},
		[](const IniCommandLine &line) {
			return line.raw && !line.explicit_destination &&
				xxmi::ParseFlowControlCommand(line.section, *line.raw, line.name_space, {nullptr, nullptr, line.pre, line.post},
						xxmi::d3d11::GetD3D11ParseEnvironment(), xxmi::d3d11::GetD3D11CommandFactory());
		},
		[](const IniCommandLine &line) {
			return ParseCommandListGeneralCommands(line.section, line.key, line.value,
					line.explicit_destination, line.pre, line.post, line.name_space);
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseIniParamOverride(line.section, line.key, line.value, line.destination, line.name_space, *line.environment);
		},
		// An invalid indexed key is already reported.
		[](const IniCommandLine &line) {
			return xxmi::IndexedIniParamPrefixLength(line.key) != 0;
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseResourceCopyTargetDirective(line.section, line.key, *line.value, line.name_space, *line.destination,
					*line.environment, *line.factory);
		},
		[](const IniCommandLine &line) {
			return xxmi::ParseResourceFilterTargetDirective(line.section, line.key, *line.value, line.name_space, *line.destination,
					*line.environment, *line.factory);
		},
	};

	return xxmi::host::ParseCommandListLine({ini_section, lhs, rhs, raw_line, command_list,
			explicit_command_list, pre_command_list, post_command_list, ini_namespace,
			&xxmi::d3d11::GetD3D11CommandFactory(), &xxmi::d3d11::GetD3D11ParseEnvironment()}, parsers);
}

static bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, const wchar_t *rhs, wstring *raw_line,
		CommandList *command_list,
		const wstring *ini_namespace)
{
	wstring srhs = wstring(rhs);

	return ParseCommandListLine(ini_section, lhs, &srhs, raw_line, command_list, command_list, nullptr, nullptr, ini_namespace);
}

static void WarnBindConflict(BindHazardTracker &tracker, CommandList *command_list, size_t old_count,
		const wchar_t *section, const wstring &ini_namespace)
{
	if (command_list->commands.size() <= old_count)
		return;

	std::optional<BindConflict> conflict = tracker.OnCommand(*command_list->commands.back());
	if (!conflict)
		return;

	IniWarningW(L"%ls bound as input %ls and output %ls, the input bind will be dropped\n - [%ls] @ [%ls]\n",
			conflict->resource.c_str(), conflict->input_slot.c_str(), conflict->output_slot.c_str(),
			section, ini_namespace.c_str());
}

// This tries to parse each line in a section in order as part of a command
// list. A list of keys that may be parsed elsewhere can be passed in so that
// it can warn about unrecognised keys and detect duplicate keys that aren't
// part of the command list.
static void ParseCommandList(const wchar_t *id,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wchar_t *whitelist[], bool register_command_lists=true)
{
	AccumulatedPhaseTimer::Slice parse_slice(reload_sub_timers.command_list_parse);

	// Catch command-list section names missing from CommandListSections.
	if (!IsCommandListSection(id)) {
		LogInfoW(L"BUG: ParseCommandList() called on a section not in the CommandListSections list: %s\n", id);
		DoubleBeepExit();
	}

	LogDebug("Registering command list: %S\n", id);
	if (register_command_lists) {
		registered_command_lists.push_back(pre_command_list);
		if (post_command_list)
			registered_command_lists.push_back(post_command_list);
	}

	IniSectionVector *section = nullptr;
	GetIniSection(&section, id);
	BindHazardTracker pre_hazards, post_hazards;

	AccumulatedPhaseTimer::Slice compile_slice(reload_sub_timers.command_list_compile);
	xxmi::CompileIniProgram(id, *section, *pre_command_list, post_command_list, whitelist, G->config.user_config,
		[&](const xxmi::IniCommandLine &line) {
			const size_t command_count = line.destination->commands.size();
			CommandNamespaceRecorder namespaces(id, line.pre, line.post);
			if (!ParseCommandListLine(line.section, line.key, line.value, line.raw,
					line.destination, line.explicit_destination, line.pre, line.post, line.name_space))
				return false;
			namespaces.Record(*line.name_space);

			LogInfoW(L"  %ls\n", line.raw->c_str());
			if (xxmi::IsBindHazardBarrier(line.key, *line.raw)) {
				pre_hazards.Reset();
				post_hazards.Reset();
			}

			WarnBindConflict(line.destination == line.pre ? pre_hazards : post_hazards,
					line.destination, command_count, line.section, *line.name_space);
			return true;
		}, WarnIniParser);
}

static void ParseConstantsSection()
{
	xxmi::ParseConstantsSection(ParseFloatValue);
}

static void ParseShaderOverrideSections()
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

// List of keys in [ShaderRegex] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *ShaderRegexIniKeys[] = {
	L"shader_model",
	L"temps",
	L"filter_index",
	// L"type" =asm/hlsl? I'd rather not encourage autofixes on HLSL
	//         shaders, because there is too much potential for trouble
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
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		pattern.append(aline);
	}

	// We also want to show the final pattern used for the regex with all
	// the newlines, blank lines, initial whitespace and ini file comments
	// stripped, so that if there is a problem the user can see exactly
	// what we used. This will look ugly, but will make errors like missing
	// \n or \s+ easier to spot.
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

	// PCRE2_INFO_ALLOPTIONS reports the final compiled option set. Log it
	// after compilation so users can see what pcre2 actually settled on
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
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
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
		// FIXME: ini parser shouldn't be converting to wide characters
		// in the first place, but we have to change types all over the
		// place to fix that, which is a large and risky refactoring
		// job for another day
		wline = &entry->raw_line;
		aline = std::string(wline->begin(), wline->end());
		LogInfo("  %s\n", aline.c_str());
		regex_pattern->replace.append(aline);
	}

	// Similar to above we want to see the final substitution string after
	// ini parsing, especially to help spot missing newlines. TODO: Add an
	// option to automatically add newlines after every ini line.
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
//   If we have a bad parse, we could wind up with a dangling half-baked
//	 command list that would crash. Now also clearing them on error exit.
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

static void ParseShaderRegexSections()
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

	// Hash any settings that may alter assembly or otherwise have an
	// effect on ShaderRegex to invalidate the cache if these change:
	hash = crc32c_hw(hash, &G->shaders.assemble_signature_comments, sizeof(G->shaders.assemble_signature_comments));
	hash = crc32c_hw(hash, &G->shaders.disassemble_undecipherable_custom_data, sizeof(G->shaders.disassemble_undecipherable_custom_data));
	hash = crc32c_hw(hash, &G->shaders.patch_cb_offsets, sizeof(G->shaders.patch_cb_offsets));

	lower = ini_sections.lower_bound(wstring(L"ShaderRegex"));
	upper = prefix_upper_bound(ini_sections, wstring(L"ShaderRegex"));
	for (i = lower; i != upper; i++) {
		section_id = &i->first;
		LogInfo("[%S]\n", section_id->c_str());

		hash = hash_ini_section(hash, section_id);

		// namespaced sections may have a dot in the namespace, so we
		// only split the string after the namespace text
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
					// TODO: Allow multiple patterns per regex group, but not before
					// our custom substitution logic is implemented to allow named capture
					// groups matched in one pattern to be substituted into another, and
					// ensure that identically named groups match in all patterns.
					//
					// Until then, the user will just have to write longer regex patterns
					// and substitutions to match everything they need in one go.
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


		// We delete the whole regex data structure if any of the subsections
		// are not present, or fail to parse or compile so that we don't end up
		// applying an incomplete regex to any shaders.
		IniWarningW(L"Disabling entire shader regex group\n - [%ls]\n", subsection_names[0].c_str());
		delete_regex_group(&subsection_names[0]);
	}
	finish_shader_regex_compile_cache_reload();

	// When we load ShaderRegex metadata from the cache we need to look up
	// the command lists and filter_index from the data structures. The
	// shader_regex_hash means we know the data structures should be
	// identical to when the shader was first cached, and since
	// shader_regex_groups is sorted the order should be the same too.
	// Copy pointers to each of the groups to a vector so we can look them
	// up directly without iterating over the map:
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

		// Duplicate hashes are permitted (or at least not warned about) for:
		// 1. Fuzzy resource description matching (no hash - will have bailed above)
		// 2. Draw context matching
		// 3. Whenever a match_priority has been specified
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
			//else {
			//	IniWarningW(L"Skipped target size update for %08lx buffer (%d -> %d)!\n - [%ls]\n", max_byte_width->first, t->override_byte_width, max_byte_width->second, t->ini_section.c_str());
			//}
		}
	}
}

static void ParseTextureOverrideSections()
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
		// Sort the TextureOverride sections sharing the same hash to
		// ensure we get consistent results when processing them.
		// TextureOverrideLess will sort by priority first and ini
		// section name second. We can't use a std::set to keep this
		// sorted, because std::set makes it const, but the
		// TextureOverride will be mutated later and that just becomes
		// a horrible mess. We could do a more efficient insertion
		// sort, but given this cost is only paid on launch and config
		// reload I'd rather keep the sorting down here at the end:
		std::sort(tolkv.second.begin(), tolkv.second.end(), TextureOverrideLess);

		// We cannot register the non-fuzzy TextureOverride command
		// lists automatically when parsing them like we do for other
		// command lists, because the command lists will move around in
		// memory as more TextureOverride sections are added to the
		// vector, and again when the vector is sorted... Thanks C++
		//
		// Might be worthwhile considering changing the data structure
		// to hold pointers so it can rearrange the pointers however it
		// likes without changing the TextureOverrides they point to,
		// similar to how the CommandList data structures work.
		for (TextureOverride &to : tolkv.second) {
			registered_command_lists.push_back(&to.command_list);
			registered_command_lists.push_back(&to.post_command_list);
		}
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476088(v=vs.85).aspx
static const wchar_t *BlendOPs[] = {
	L"",
	L"ADD",
	L"SUBTRACT",
	L"REV_SUBTRACT",
	L"MIN",
	L"MAX",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476086(v=vs.85).aspx
static const wchar_t *BlendFactors[] = {
	L"",
	L"ZERO",
	L"ONE",
	L"SRC_COLOR",
	L"INV_SRC_COLOR",
	L"SRC_ALPHA",
	L"INV_SRC_ALPHA",
	L"DEST_ALPHA",
	L"INV_DEST_ALPHA",
	L"DEST_COLOR",
	L"INV_DEST_COLOR",
	L"SRC_ALPHA_SAT",
	L"",
	L"",
	L"BLEND_FACTOR",
	L"INV_BLEND_FACTOR",
	L"SRC1_COLOR",
	L"INV_SRC1_COLOR",
	L"SRC1_ALPHA",
	L"INV_SRC1_ALPHA",
};

static void ParseBlendOp(wchar_t *key, wchar_t *val, D3D11_BLEND_OP *op, D3D11_BLEND *src, D3D11_BLEND *dst)
{
	wchar_t op_buf[32], src_buf[32], dst_buf[32];
	int i;

	i = swscanf_s(val, L"%s %s %s",
			op_buf, (unsigned)ARRAYSIZE(op_buf),
			src_buf, (unsigned)ARRAYSIZE(src_buf),
			dst_buf, (unsigned)ARRAYSIZE(dst_buf));
	if (i != 3) {
		IniWarningW(L"Unrecognised %ls=%ls\n", key, val);
		return;
	}

	try {
		*op = (D3D11_BLEND_OP)ParseEnum(op_buf, L"D3D11_BLEND_OP_", BlendOPs, ARRAYSIZE(BlendOPs), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend operation %ls\n", op_buf);
	}

	try {
		*src = (D3D11_BLEND)ParseEnum(src_buf, L"D3D11_BLEND_", BlendFactors, ARRAYSIZE(BlendFactors), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend source factor %ls\n", src_buf);
	}

	try {
		*dst = (D3D11_BLEND)ParseEnum(dst_buf, L"D3D11_BLEND_", BlendFactors, ARRAYSIZE(BlendFactors), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised blend destination factor %ls\n", dst_buf);
	}
}

static bool ParseBlendRenderTarget(
		D3D11_RENDER_TARGET_BLEND_DESC *desc,
		D3D11_RENDER_TARGET_BLEND_DESC *mask,
		const wchar_t *section, int index)
{
	wchar_t setting[MAX_PATH];
	bool override = false;
	wchar_t key[32];
	bool found;

	wcscpy(key, L"blend");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"blend[%i]", index);
	if (GetIniStringAndLog(section, key, 0, setting, MAX_PATH)) {
		override = true;

		// Special value to disable blending:
		if (!_wcsicmp(setting, L"disable")) {
			desc->BlendEnable = false;
			mask->BlendEnable = 0;
			return true;
		}

		ParseBlendOp(key, setting,
				&desc->BlendOp,
				&desc->SrcBlend,
				&desc->DestBlend);
		mask->BlendOp = (D3D11_BLEND_OP)0;
		mask->SrcBlend = (D3D11_BLEND)0;
		mask->DestBlend = (D3D11_BLEND)0;
	}

	wcscpy(key, L"alpha");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"alpha[%i]", index);
	if (GetIniStringAndLog(section, key, 0, setting, MAX_PATH)) {
		override = true;
		ParseBlendOp(key, setting,
				&desc->BlendOpAlpha,
				&desc->SrcBlendAlpha,
				&desc->DestBlendAlpha);
		mask->BlendOpAlpha = (D3D11_BLEND_OP)0;
		mask->SrcBlendAlpha = (D3D11_BLEND)0;
		mask->DestBlendAlpha = (D3D11_BLEND)0;
	}

	wcscpy(key, L"mask");
	if (index >= 0)
		swprintf_s(key, ARRAYSIZE(key), L"mask[%i]", index);
	desc->RenderTargetWriteMask = GetIniHexString(section, key, D3D11_COLOR_WRITE_ENABLE_ALL, &found);
	if (found) {
		override = true;
		mask->RenderTargetWriteMask = 0;
	}

	if (override) {
		desc->BlendEnable = true;
		mask->BlendEnable = 0;
	}

	return override;
}

static void ParseBlendState(CustomShader *shader, const wchar_t *section)
{
	D3D11_BLEND_DESC *desc = &shader->blend_desc;
	D3D11_BLEND_DESC *mask = &shader->blend_mask;
	wchar_t key[32];
	int i;
	bool found;

	memset(desc, 0, sizeof(D3D11_BLEND_DESC));
	memset(mask, 0xff, sizeof(D3D11_BLEND_DESC));

	// Set a default blend state for any missing values:
	desc->IndependentBlendEnable = false;
	desc->RenderTarget[0].BlendEnable = false;
	desc->RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
	desc->RenderTarget[0].DestBlend = D3D11_BLEND_ZERO;
	desc->RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	desc->RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	desc->RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ZERO;
	desc->RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	desc->RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

	// Any blend states that are specified without a render target index
	// are propagated to all render targets:
	if (ParseBlendRenderTarget(&desc->RenderTarget[0], &mask->RenderTarget[0], section, -1))
		shader->blend_override = 1;
	for (i = 1; i < 8; i++) {
		memcpy(&desc->RenderTarget[i], &desc->RenderTarget[0], sizeof(D3D11_RENDER_TARGET_BLEND_DESC));
		memcpy(&mask->RenderTarget[i], &mask->RenderTarget[0], sizeof(D3D11_RENDER_TARGET_BLEND_DESC));
	}

	// We check all render targets again with the [%i] syntax. We do the
	// first one again since the last time was for default, while this is
	// for the specific target:
	for (i = 0; i < 8; i++) {
		if (ParseBlendRenderTarget(&desc->RenderTarget[i], &mask->RenderTarget[i], section, i)) {
			shader->blend_override = 1;
			desc->IndependentBlendEnable = true;
			mask->IndependentBlendEnable = 0;
		}
	}

	desc->AlphaToCoverageEnable = GetIniBool(section, L"alpha_to_coverage", false, &found);
	if (found) {
		shader->blend_override = 1;
		mask->AlphaToCoverageEnable = 0;
	}

	for (i = 0; i < 4; i++) {
		swprintf_s(key, ARRAYSIZE(key), L"blend_factor[%i]", i);
		shader->blend_factor[i] = GetIniFloat(section, key, 0.0f, &found);
		if (found) {
			shader->blend_override = 1;
			shader->blend_factor_merge_mask[i] = 0;
		}
	}

	shader->blend_sample_mask = GetIniHexString(section, L"sample_mask", 0xffffffff, &found);
	if (found) {
		shader->blend_override = 1;
		shader->blend_sample_mask_merge_mask = 0;
	}

	if (GetIniBool(section, L"blend_state_merge", false, nullptr))
		shader->blend_override = 2;
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476113(v=vs.85).aspx
static const wchar_t *DepthWriteMasks[] = {
	L"ZERO",
	L"ALL",
};


// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476101(v=vs.85).aspx
static const wchar_t *ComparisonFuncs[] = {
	L"",
	L"NEVER",
	L"LESS",
	L"EQUAL",
	L"LESS_EQUAL",
	L"GREATER",
	L"NOT_EQUAL",
	L"GREATER_EQUAL",
	L"ALWAYS",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476219(v=vs.85).aspx
static const wchar_t *StencilOps[] = {
	L"",
	L"KEEP",
	L"ZERO",
	L"REPLACE",
	L"INCR_SAT",
	L"DECR_SAT",
	L"INVERT",
	L"INCR",
	L"DECR",
};

static void ParseStencilOp(wchar_t *key, wchar_t *val, D3D11_DEPTH_STENCILOP_DESC *desc)
{
	wchar_t func_buf[32], both_pass_buf[32], depth_fail_buf[32], stencil_fail_buf[32];
	int i;

	i = swscanf_s(val, L"%s %s %s %s",
			func_buf, (unsigned)ARRAYSIZE(func_buf),
			both_pass_buf, (unsigned)ARRAYSIZE(both_pass_buf),
			depth_fail_buf, (unsigned)ARRAYSIZE(depth_fail_buf),
			stencil_fail_buf, (unsigned)ARRAYSIZE(stencil_fail_buf));
	if (i != 4) {
		IniWarningW(L"Unrecognised %ls=%ls\n", key, val);
		return;
	}

	try {
		desc->StencilFunc = (D3D11_COMPARISON_FUNC)ParseEnum(func_buf, L"D3D11_COMPARISON_", ComparisonFuncs, ARRAYSIZE(ComparisonFuncs), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil function %ls\n", func_buf);
	}

	try {
		desc->StencilPassOp = (D3D11_STENCIL_OP)ParseEnum(both_pass_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil + depth pass operation %ls\n", both_pass_buf);
	}

	try {
		desc->StencilDepthFailOp = (D3D11_STENCIL_OP)ParseEnum(depth_fail_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil pass / depth fail operation %ls\n", depth_fail_buf);
	}

	try {
		desc->StencilFailOp = (D3D11_STENCIL_OP)ParseEnum(stencil_fail_buf, L"D3D11_STENCIL_OP_", StencilOps, ARRAYSIZE(StencilOps), 1);
	} catch (EnumParseError) {
		IniWarningW(L"Unrecognised stencil fail operation %ls\n", stencil_fail_buf);
	}
}

static void ParseDepthStencilState(CustomShader *shader, const wchar_t *section)
{
	D3D11_DEPTH_STENCIL_DESC *desc = &shader->depth_stencil_desc;
	D3D11_DEPTH_STENCIL_DESC *mask = &shader->depth_stencil_mask;
	wchar_t setting[MAX_PATH];
	wchar_t key[32];
	bool found;

	memset(desc, 0, sizeof(D3D11_DEPTH_STENCIL_DESC));
	memset(mask, 0xff, sizeof(D3D11_DEPTH_STENCIL_DESC));

	// Set a default stencil state for any missing values:
	desc->StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
	desc->StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
	desc->FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
	desc->FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
	desc->FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
	desc->BackFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;

	desc->DepthEnable = GetIniBool(section, L"depth_enable", true, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthEnable = 0;
	}

	desc->DepthWriteMask = (D3D11_DEPTH_WRITE_MASK)GetIniEnum(section, L"depth_write_mask", D3D11_DEPTH_WRITE_MASK_ALL, &found,
			L"D3D11_DEPTH_WRITE_MASK_", DepthWriteMasks, ARRAYSIZE(DepthWriteMasks), 0);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthWriteMask = (D3D11_DEPTH_WRITE_MASK)0;
	}

	desc->DepthFunc = (D3D11_COMPARISON_FUNC)GetIniEnum(section, L"depth_func", D3D11_COMPARISON_LESS, &found,
			L"D3D11_COMPARISON_", ComparisonFuncs, ARRAYSIZE(ComparisonFuncs), 1);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->DepthFunc = (D3D11_COMPARISON_FUNC)0;
	}

	desc->StencilEnable = GetIniBool(section, L"stencil_enable", false, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilEnable = 0;
	}

	desc->StencilReadMask = GetIniHexString(section, L"stencil_read_mask", D3D11_DEFAULT_STENCIL_READ_MASK, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilReadMask = 0;
	}

	desc->StencilWriteMask = GetIniHexString(section, L"stencil_write_mask", D3D11_DEFAULT_STENCIL_WRITE_MASK, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		mask->StencilWriteMask = 0;
	}

	if (GetIniStringAndLog(section, L"stencil_front", 0, setting, MAX_PATH)) {
		shader->depth_stencil_override = 1;
		ParseStencilOp(key, setting, &desc->FrontFace);
		memset(&mask->FrontFace, 0, sizeof(D3D11_DEPTH_STENCILOP_DESC));
	}

	if (GetIniStringAndLog(section, L"stencil_back", 0, setting, MAX_PATH)) {
		shader->depth_stencil_override = 1;
		ParseStencilOp(key, setting, &desc->BackFace);
		memset(&mask->BackFace, 0, sizeof(D3D11_DEPTH_STENCILOP_DESC));
	}

	shader->stencil_ref = GetIniInt(section, L"stencil_ref", 0, &found);
	if (found) {
		shader->depth_stencil_override = 1;
		shader->stencil_ref_mask = 0;
	}

	if (GetIniBool(section, L"depth_stencil_state_merge", false, nullptr))
		shader->depth_stencil_override = 2;
}

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476131(v=vs.85).aspx
static const wchar_t *FillModes[] = {
	L"",
	L"",
	L"WIREFRAME",
	L"SOLID",
};

// https://msdn.microsoft.com/en-us/library/windows/desktop/ff476108(v=vs.85).aspx
static const wchar_t *CullModes[] = {
	L"",
	L"NONE",
	L"FRONT",
	L"BACK",
};

// Actually a bool
static const wchar_t *FrontDirection[] = {
	L"Clockwise",
	L"CounterClockwise",
};

static void ParseRSState(CustomShader *shader, const wchar_t *section)
{
	D3D11_RASTERIZER_DESC *desc = &shader->rs_desc;
	D3D11_RASTERIZER_DESC *mask = &shader->rs_mask;
	bool found;

	memset(mask, 0xff, sizeof(D3D11_RASTERIZER_DESC));

	desc->FillMode = (D3D11_FILL_MODE)GetIniEnum(section, L"fill", D3D11_FILL_SOLID, &found,
			L"D3D11_FILL_", FillModes, ARRAYSIZE(FillModes), 2);
	if (found) {
		shader->rs_override = 1;
		mask->FillMode = (D3D11_FILL_MODE)0;
	}

	desc->CullMode = (D3D11_CULL_MODE)GetIniEnum(section, L"cull", D3D11_CULL_BACK, &found,
			L"D3D11_CULL_", CullModes, ARRAYSIZE(CullModes), 1);
	if (found) {
		shader->rs_override = 1;
		mask->CullMode = (D3D11_CULL_MODE)0;
	}

	desc->FrontCounterClockwise = (BOOL)GetIniEnum(section, L"front", 0, &found,
			nullptr, FrontDirection, ARRAYSIZE(FrontDirection), 0);
	if (found) {
		shader->rs_override = 1;
		mask->FrontCounterClockwise = 0;
	}

	desc->DepthBias = GetIniInt(section, L"depth_bias", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthBias = 0;
	}

	desc->DepthBiasClamp = GetIniFloat(section, L"depth_bias_clamp", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthBiasClamp = 0;
	}

	desc->SlopeScaledDepthBias = GetIniFloat(section, L"slope_scaled_depth_bias", 0, &found);
	if (found) {
		shader->rs_override = 1;
		mask->SlopeScaledDepthBias = 0;
	}

	desc->DepthClipEnable = GetIniBool(section, L"depth_clip_enable", true, &found);
	if (found) {
		shader->rs_override = 1;
		mask->DepthClipEnable = 0;
	}

	desc->ScissorEnable = GetIniBool(section, L"scissor_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->ScissorEnable = 0;
	}

	desc->MultisampleEnable = GetIniBool(section, L"multisample_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->MultisampleEnable = 0;
	}

	desc->AntialiasedLineEnable = GetIniBool(section, L"antialiased_line_enable", false, &found);
	if (found) {
		shader->rs_override = 1;
		mask->AntialiasedLineEnable = 0;
	}

	if (GetIniBool(section, L"rasterizer_state_merge", false, nullptr))
		shader->rs_override = 2;
}

struct PrimitiveTopology {
	const wchar_t *name;
	int val;
};

static const struct PrimitiveTopology PrimitiveTopologies[] = {
	{ L"UNDEFINED", 0},
	{ L"POINT_LIST", 1},
	{ L"LINE_LIST", 2},
	{ L"LINE_STRIP", 3},
	{ L"TRIANGLE_LIST", 4},
	{ L"TRIANGLE_STRIP", 5},
	{ L"LINE_LIST_ADJ", 10},
	{ L"LINE_STRIP_ADJ", 11},
	{ L"TRIANGLE_LIST_ADJ", 12},
	{ L"TRIANGLE_STRIP_ADJ", 13},
	{ L"1_CONTROL_POINT_PATCH_LIST", 33},
	{ L"2_CONTROL_POINT_PATCH_LIST", 34},
	{ L"3_CONTROL_POINT_PATCH_LIST", 35},
	{ L"4_CONTROL_POINT_PATCH_LIST", 36},
	{ L"5_CONTROL_POINT_PATCH_LIST", 37},
	{ L"6_CONTROL_POINT_PATCH_LIST", 38},
	{ L"7_CONTROL_POINT_PATCH_LIST", 39},
	{ L"8_CONTROL_POINT_PATCH_LIST", 40},
	{ L"9_CONTROL_POINT_PATCH_LIST", 41},
	{ L"10_CONTROL_POINT_PATCH_LIST", 42},
	{ L"11_CONTROL_POINT_PATCH_LIST", 43},
	{ L"12_CONTROL_POINT_PATCH_LIST", 44},
	{ L"13_CONTROL_POINT_PATCH_LIST", 45},
	{ L"14_CONTROL_POINT_PATCH_LIST", 46},
	{ L"15_CONTROL_POINT_PATCH_LIST", 47},
	{ L"16_CONTROL_POINT_PATCH_LIST", 48},
	{ L"17_CONTROL_POINT_PATCH_LIST", 49},
	{ L"18_CONTROL_POINT_PATCH_LIST", 50},
	{ L"19_CONTROL_POINT_PATCH_LIST", 51},
	{ L"20_CONTROL_POINT_PATCH_LIST", 52},
	{ L"21_CONTROL_POINT_PATCH_LIST", 53},
	{ L"22_CONTROL_POINT_PATCH_LIST", 54},
	{ L"23_CONTROL_POINT_PATCH_LIST", 55},
	{ L"24_CONTROL_POINT_PATCH_LIST", 56},
	{ L"25_CONTROL_POINT_PATCH_LIST", 57},
	{ L"26_CONTROL_POINT_PATCH_LIST", 58},
	{ L"27_CONTROL_POINT_PATCH_LIST", 59},
	{ L"28_CONTROL_POINT_PATCH_LIST", 60},
	{ L"29_CONTROL_POINT_PATCH_LIST", 61},
	{ L"30_CONTROL_POINT_PATCH_LIST", 62},
	{ L"31_CONTROL_POINT_PATCH_LIST", 63},
	{ L"32_CONTROL_POINT_PATCH_LIST", 64},
};

static void ParseTopology(CustomShader *shader, const wchar_t *section)
{
	const wchar_t *prefix = L"D3D11_PRIMITIVE_TOPOLOGY_";
	size_t prefix_len;
	wchar_t val[MAX_PATH];
	wchar_t *ptr;
	int i;

	shader->topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;

	if (!GetIniStringAndLog(section, L"topology", 0, val, MAX_PATH))
		return;

	prefix_len = wcslen(prefix);
	ptr = val;
	if (!_wcsnicmp(ptr, prefix, prefix_len))
		ptr += prefix_len;


	for (i = 1; i < ARRAYSIZE(PrimitiveTopologies); i++) {
		if (!_wcsicmp(ptr, PrimitiveTopologies[i].name)) {
			shader->topology = (D3D11_PRIMITIVE_TOPOLOGY)PrimitiveTopologies[i].val;
			return;
		}

	}

	IniWarningW(L"Unrecognised primitive topology=%ls\n - [%ls]\n", val, section);
}

static void ParseSamplerState(CustomShader *shader, const wchar_t *section)
{
	D3D11_SAMPLER_DESC* desc = &shader->sampler_desc;
	wchar_t setting[MAX_PATH];

	memset(desc, 0, sizeof(D3D11_SAMPLER_DESC));

	//TODO: do not really understand the difference between normal and comparison filter 
	// and how they are depending on the comparison func. 
	// just used one ==> need further reconsideration
	desc->Filter = D3D11_FILTER_COMPARISON_ANISOTROPIC;
	desc->AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	desc->MipLODBias = 0.0f;
	desc->MaxAnisotropy = 1;
	desc->ComparisonFunc = D3D11_COMPARISON_ALWAYS;
	desc->BorderColor[0] = 0;
	desc->BorderColor[1] = 0;
	desc->BorderColor[2] = 0;
	desc->BorderColor[3] = 0;
	desc->MinLOD = 0;
	desc->MaxLOD = 1;

	if (GetIniStringAndLog(section, L"sampler", 0, setting, MAX_PATH))
	{
		if (!_wcsicmp(setting, L"null"))
			return;

		if (!_wcsicmp(setting, L"point_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_MIN_LINEAR_MAG_MIP_POINT;
			shader->sampler_override = 1;
			return;
		}

		if (!_wcsicmp(setting, L"linear_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;
			shader->sampler_override = 1;
			return;
		}

		if (!_wcsicmp(setting, L"anisotropic_filter"))
		{
			desc->Filter = D3D11_FILTER_COMPARISON_ANISOTROPIC;
			desc->MaxAnisotropy = 16; // TODO: is 16 necessary or maybe it should be provided by the config ini?
			shader->sampler_override = 1;
			return;
		}

		IniWarningW(L"Unknown sampler \"%ls\"\n - [%ls]\n", setting, section);
	}
}


// List of keys in [CustomShader] sections that are processed in this
// function. Used by ParseCommandList to find any unrecognised lines.
const wchar_t *CustomShaderIniKeys[] = {
	L"vs", L"hs", L"ds", L"gs", L"ps", L"cs",
	L"max_executions_per_frame", L"flags",
	// OM Blend State overrides:
	L"blend", L"alpha", L"mask",
	L"blend[0]", L"blend[1]", L"blend[2]", L"blend[3]",
	L"blend[4]", L"blend[5]", L"blend[6]", L"blend[7]",
	L"alpha[0]", L"alpha[1]", L"alpha[2]", L"alpha[3]",
	L"alpha[4]", L"alpha[5]", L"alpha[6]", L"alpha[7]",
	L"mask[0]", L"mask[1]", L"mask[2]", L"mask[3]",
	L"mask[4]", L"mask[5]", L"mask[6]", L"mask[7]",
	L"alpha_to_coverage", L"sample_mask",
	L"blend_factor[0]", L"blend_factor[1]",
	L"blend_factor[2]", L"blend_factor[3]",
	L"blend_state_merge",
	// OM Depth Stencil State overrides:
	L"depth_enable", L"depth_write_mask", L"depth_func",
	L"stencil_enable", L"stencil_read_mask", L"stencil_write_mask",
	L"stencil_front", L"stencil_back", L"stencil_ref",
	L"depth_stencil_state_merge",
	// RS State overrides:
	L"fill", L"cull", L"front", L"depth_bias", L"depth_bias_clamp",
	L"slope_scaled_depth_bias", L"depth_clip_enable", L"scissor_enable",
	L"multisample_enable", L"antialiased_line_enable",
	L"rasterizer_state_merge",
	// IA State overrides:
	L"topology",
	// Sampler State overrides
	L"sampler", // TODO: add additional sampler parameter 
				// For now due to the lack of sampler as a custom resource only filtering is added no further parameter are implemented
	nullptr
};
static void _EnumerateCustomShaderSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring shader_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be
		// consistent in the unordered_map:
		shader_id = i->first;
		std::transform(shader_id.begin(), shader_id.end(), shader_id.begin(), ::towlower);

		// Construct a custom shader in the global list:
		customShaders[shader_id];
	}
}
static void EnumerateCustomShaderSections()
{
	IniSections::iterator lower, upper;

	customShaders.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCustomShader"));
	_EnumerateCustomShaderSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CustomShader"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CustomShader"));
	_EnumerateCustomShaderSections(lower, upper);
}
static void ParseCustomShaderSections()
{
	CustomShaders::iterator i;
	const wstring *shader_id;
	CustomShader *custom_shader;
	wchar_t setting[MAX_PATH];
	bool failed;
	wstring namespace_path;

	for (i = customShaders.begin(); i != customShaders.end(); i++) {
		shader_id = &i->first;
		custom_shader = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", shader_id->c_str());

		failed = false;

		// Flags is currently just applied to every shader in the chain
		// because it's so rarely needed and it doesn't really matter.
		// We can add vs_flags and so on later if we really need to.
		if (GetIniStringAndLog(shader_id->c_str(), L"flags", 0, setting, MAX_PATH)) {
			custom_shader->compile_flags = parse_enum_option_string<const wchar_t *, D3DCompileFlags, wchar_t*>
				(D3DCompileFlagNames, setting, nullptr);
		}

		get_namespaced_section_path(i->first.c_str(), &namespace_path);

		if (GetIniString(shader_id->c_str(), L"vs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('v', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"hs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('h', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ds", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('d', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"gs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('g', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"ps", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('p', setting, shader_id, &namespace_path);
		if (GetIniString(shader_id->c_str(), L"cs", 0, setting, MAX_PATH))
			failed |= custom_shader->compile('c', setting, shader_id, &namespace_path);

		if (failed) {
			// Don't want to allow a shader to be run if it had an
			// error since we are likely to call Draw or Dispatch.
			// We used to erase this from the customShaders map, but
			// now that the command list in [Constants] is parsed
			// first there could still be a pointer to the erased
			// section. Just skip further processing so the command
			// list in this section is empty, and it will be
			// removed during the optimise_command_lists() call.
			IniWarningBeep();
			continue;
		}

		ParseBlendState(custom_shader, shader_id->c_str());
		ParseDepthStencilState(custom_shader, shader_id->c_str());
		ParseRSState(custom_shader, shader_id->c_str());
		ParseTopology(custom_shader, shader_id->c_str());
		ParseSamplerState(custom_shader, shader_id->c_str());

		custom_shader->max_executions_per_frame =
			GetIniInt(shader_id->c_str(), L"max_executions_per_frame", 0, nullptr);

		ParseCommandList(shader_id->c_str(), &custom_shader->command_list, &custom_shader->post_command_list, CustomShaderIniKeys);
	}
}

// "Explicit" means that this parses command lists sections that are
// *explicitly* called [CommandList*], as opposed to other sections that are
// implicitly command lists (such as ShaderOverride, Present, etc).
static void _EnumerateExplicitCommandListSections(IniSections::iterator lower, IniSections::iterator upper)
{
	IniSections::iterator i;
	wstring section_id;

	for (i = lower; i != upper; i++) {
		// Convert section name to lower case so our keys will be
		// consistent in the unordered_map:
		section_id = i->first;
		std::transform(section_id.begin(), section_id.end(), section_id.begin(), ::towlower);

		// Construct an explicit command list section in the global list:
		explicitCommandListSections[section_id];
	}
}
static void EnumerateExplicitCommandListSections()
{
	IniSections::iterator lower, upper;

	explicitCommandListSections.clear();

	lower = ini_sections.lower_bound(wstring(L"BuiltInCommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"BuiltInCommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);

	lower = ini_sections.lower_bound(wstring(L"CommandList"));
	upper = prefix_upper_bound(ini_sections, wstring(L"CommandList"));
	_EnumerateExplicitCommandListSections(lower, upper);
}

static void ParseExplicitCommandListSections()
{
	ExplicitCommandListSections::iterator i;
	ExplicitCommandListSection *command_list_section;
	const wstring *section_id;

	for (i = explicitCommandListSections.begin(); i != explicitCommandListSections.end(); i++) {
		section_id = &i->first;
		command_list_section = &i->second;

		// FIXME: This will be logged in lower case. It would be better
		// to use the original case, but not a big deal:
		LogInfoW(L"[%s]\n", section_id->c_str());
		ParseCommandList(section_id->c_str(), &command_list_section->command_list, &command_list_section->post_command_list, nullptr);
	}
}

void FlagConfigReload(void *private_data)
{
	// When we reload the configuration, we are going to clear the existing
	// key bindings and reassign them. Naturally this is not a safe thing
	// to do from inside a key binding callback, so we just set a flag and
	// do this after the input subsystem has finished dispatching calls.
	G->config.gReloadConfigPending = true;

	// We defer wiping the user config (if requested) until the reload in
	// case something marks the user config as dirty between now and then:
	G->config.gWipeUserConfig = !!private_data;
}

bool RegisterIniKeyBinding(LPCWSTR app, LPCWSTR iniKey,
		InputCallback down_cb, InputCallback up_cb, int auto_repeat,
		void *private_data, InputDisableScope input_disable_scope)
{
	shared_ptr<InputCallbacks> callbacks = make_shared<InputCallbacks>(down_cb, up_cb, private_data);
	wchar_t keyName[MAX_PATH];

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return false;

	RegisterKeyBinding(iniKey, keyName, callbacks, auto_repeat, 0, 0, input_disable_scope);
	return true;
}

// Format a key binding from the ini file into a user friendly manner, intended
// for cases where we might want to show a key binding on the overlay.
// "no_modifiers VK_F10" -> "F10"
// "ctrl alt no_shift VK_F10" -> "Ctrl+Alt+F10"
wstring user_friendly_ini_key_binding(LPCWSTR app, LPCWSTR iniKey)
{
	wchar_t keyName[MAX_PATH];
	wstring ret;

	if (!GetIniString(app, iniKey, 0, keyName, MAX_PATH))
		return L"<None>";

	std::wistringstream tokens(keyName);
	std::wstring token;

	while (std::getline(tokens, token, L' ')) {
		if (!_wcsnicmp(token.c_str(), L"no_", 3))
			continue;

		if (!_wcsnicmp(token.c_str(), L"VK_", 3))
			token.erase(0, 3);

		if (token.empty())
			continue;

		if (!ret.empty())
			ret += L'+';

		token[0] = towupper(token[0]);
		std::transform(token.begin() + 1, token.end(), token.begin() + 1, ::towlower);

		ret += token;
	}

	return ret;
}

void ToggleInput(void *private_data)
{
	input_settings.disable_input = !input_settings.disable_input;
	LogOverlayW(LOG_INFO, L"> %ls %ls key bindings\n", input_settings.disable_input ? L"Disabled" : L"Enabled", lookup_enum_name(InputDisableScopeNames, input_settings.disable_scope));
}

static void ToggleFullScreen(void *private_data)
{
	// SCREEN_FULLSCREEN has several options now, so to preserve the
	// current setting when toggled off we negate it:
	G->config.SCREEN_FULLSCREEN = -G->config.SCREEN_FULLSCREEN;
	LogInfo("> full screen forcing toggled to %d (will not take effect until next mode switch)\n", G->config.SCREEN_FULLSCREEN);
}

static void ForceFullScreen(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	IDXGISwapChain1 *swap_chain;

	if (!device)
		return;

	xxmi::d3d11::D3D11SwapChain *swapchain = device->GetSwapChain();

	LogInfo("> Switching to exclusive full screen mode\n");

	if (!swapchain) {
		LogOverlay(LOG_DIRE, "force_full_screen_on_key: Unable to find swap chain\n");
		return;
	}

	swap_chain = swapchain->GetOrigSwapChain1();

	swap_chain->SetFullscreenState(TRUE, nullptr);
	swap_chain->ResizeBuffers(0, 0, 0, DXGI_FORMAT_UNKNOWN, DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH);
}

static void warn_of_conflicting_d3dx(wchar_t *dll_ini_path)
{
	wchar_t exe_ini_path[MAX_PATH];
	DWORD attrib;

	if (!GetModuleFileName(nullptr, exe_ini_path, MAX_PATH))
		return;
	wcsrchr(exe_ini_path, L'\\')[1] = 0;
	wcscat(exe_ini_path, L"d3dx.ini");

	if (!wcscmp(dll_ini_path, exe_ini_path))
		return;

	attrib = GetFileAttributes(exe_ini_path);
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;

	LogOverlay(LOG_WARNING, "Detected a conflicting d3dx.ini in the game directory that is not being used.\n"
			"Using this configuration: %S\n", dll_ini_path);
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

// Loaders below are called from LoadConfigFile() exactly where their block
// sits in the original loading order; non-global statements (logging, INI
// parsing, key bindings, orchestration) stay in LoadConfigFile.

static void LoadLoggingGlobals()
{
	G->runtime.dump_all_profiles = GetIniBool(L"Logging", L"dump_all_profiles", false, nullptr);

	if (GetIniBool(L"Logging", L"debug_locks", false, nullptr))
		enable_lock_dependency_checks();

	G->config.gShowWarnings = GetIniBool(L"Logging", L"show_warnings", true, nullptr);
}

static void LoadSystemInitGlobals()
{
	// Allows to delay DLL initialization by given ms count
	G->config.gDllInitializationDelay = GetIniInt(L"System", L"dll_initialization_delay", 0, nullptr);

	// If enabled, prevents loading of includes during initialization
	G->config.gSkipEarlyIncludesLoad = GetIniBool(L"System", L"skip_early_includes_load", true, nullptr);

	// Allows to delay initial config reload (any negative number disables it)
	G->config.gConfigInitializationDelay = GetIniInt(L"System", L"config_initialization_delay", 0, nullptr);
	if (G->config.gConfigInitializationDelay < 0) {
		G->config.gConfigInitialized = true;
	}
}

// Read after the includes are parsed, so they can override these settings.
static void LoadSystemGlobals()
{
	// Allows to change interval between persistent vars autosaving to d3dx_user.ini (any negative number to disable it)
	G->config.gSettingsAutoSaveInterval = GetIniInt(L"System", L"settings_auto_save_interval", 60, nullptr);
	if (G->config.gSettingsAutoSaveInterval < 0) {
		G->config.gSettingsAutoSaveInterval = 2147483647;
	}

	// Controls whether saved values of persistent variables should be cleared when source mods are no longer detected (disabled or removed).
	G->config.clear_unknown_settings = GetIniBool(L"System", L"clear_unknown_settings", true, nullptr);

	// Allows to configure fallback screen resolution to be used as return for `window_width` and `window_height`
	G->config.gFallbackScreenWidth = GetIniInt(L"System", L"screen_width", 1920, nullptr);
	if (G->config.gFallbackScreenWidth < 640 || G->config.gFallbackScreenWidth > 15360) {
		G->config.gFallbackScreenWidth = 1920;
	}
	G->config.gFallbackScreenHeight = GetIniInt(L"System", L"screen_height", 1080, nullptr);
	if (G->config.gFallbackScreenHeight < 480 || G->config.gFallbackScreenHeight > 8640) {
		G->config.gFallbackScreenHeight = 1080;
	}

	G->runtime.gForceDetectColorSpace = GetIniBool(L"System", L"force_detect_color_space", false, nullptr);
}

static void LoadDeviceGlobals()
{
	wchar_t setting[MAX_PATH];

	G->config.SCREEN_WIDTH = GetIniInt(L"Device", L"width", -1, nullptr);
	G->config.SCREEN_HEIGHT = GetIniInt(L"Device", L"height", -1, nullptr);
	G->config.SCREEN_REFRESH = GetIniInt(L"Device", L"refresh_rate", -1, nullptr);

	if (GetIniStringAndLog(L"Device", L"filter_refresh_rate", 0, setting, MAX_PATH))
	{
		swscanf_s(setting, L"%d,%d,%d,%d,%d,%d,%d,%d,%d,%d",
			G->config.FILTER_REFRESH + 0, G->config.FILTER_REFRESH + 1, G->config.FILTER_REFRESH + 2, G->config.FILTER_REFRESH + 3, 
			G->config.FILTER_REFRESH + 4, G->config.FILTER_REFRESH + 5, G->config.FILTER_REFRESH + 6, G->config.FILTER_REFRESH + 7, 
			G->config.FILTER_REFRESH + 8, G->config.FILTER_REFRESH + 9);
	}

	G->config.SCREEN_FULLSCREEN = GetIniInt(L"Device", L"full_screen", -1, nullptr);
	RegisterIniKeyBinding(L"Device", L"toggle_full_screen", ToggleFullScreen, nullptr, 0, nullptr);
	RegisterIniKeyBinding(L"Device", L"force_full_screen_on_key", ForceFullScreen, nullptr, 0, nullptr);
	G->config.SCREEN_ALLOW_COMMANDS = GetIniBool(L"Device", L"allow_windowcommands", false, nullptr);
	G->runtime.mResolutionInfo.from = GetIniEnumClass(L"Device", L"get_resolution_from", GetResolutionFrom::INVALID, nullptr, GetResolutionFromNames);
}

// What the user wrote in cache_resource_data, kept apart from the types region hashing adds on top.
static DataCacheBindFlags user_cache_resource_data = DataCacheBindFlags::INVALID;

// Cross-cluster loader: the one place a loader interleaves shaders, resources
// and runtime writes. Source order is preserved on purpose, so the writes keep
// their original positions among each other rather than grouping per cluster.
static void LoadRenderingGlobals()
{
	wchar_t setting[MAX_PATH];

	G->resources.shader_hash_type = GetIniEnumClass(L"Rendering", L"shader_hash", ShaderHashType::FNV, nullptr, ShaderHashNames);
	G->resources.texture_hash_version = GetIniInt(L"Rendering", L"texture_hash", 0, nullptr);

	G->resources.dhash_mip_size = GetIniInt(L"Rendering", L"dhash_mip_size", 256, nullptr);
	G->resources.dhash_allow_rehash = GetIniBool(L"Rendering", L"dhash_allow_rehash", false, nullptr);

	if (GetIniStringAndLog(L"Rendering", L"override_directory", 0, G->shaders.SHADER_PATH, MAX_PATH))
	{
		while (G->shaders.SHADER_PATH[wcslen(G->shaders.SHADER_PATH) - 1] == L' ')
			G->shaders.SHADER_PATH[wcslen(G->shaders.SHADER_PATH) - 1] = 0;
		if (G->shaders.SHADER_PATH[1] != ':' && G->shaders.SHADER_PATH[0] != '\\')
		{
			GetModuleFileName(migoto_handle, setting, MAX_PATH);
			wcsrchr(setting, L'\\')[1] = 0;
			wcscat(setting, G->shaders.SHADER_PATH);
			wcscpy(G->shaders.SHADER_PATH, setting);
		}
		// Create directory?
		CreateDirectoryEnsuringAccess(G->shaders.SHADER_PATH);
		ScopedPhaseTimer index_timer("ShaderFixes index");
		RebuildShaderFixesIndex();
	}
	if (GetIniStringAndLog(L"Rendering", L"cache_directory", 0, G->shaders.SHADER_CACHE_PATH, MAX_PATH))
	{
		while (G->shaders.SHADER_CACHE_PATH[wcslen(G->shaders.SHADER_CACHE_PATH) - 1] == L' ')
			G->shaders.SHADER_CACHE_PATH[wcslen(G->shaders.SHADER_CACHE_PATH) - 1] = 0;
		if (G->shaders.SHADER_CACHE_PATH[1] != ':' && G->shaders.SHADER_CACHE_PATH[0] != '\\')
		{
			GetModuleFileName(migoto_handle, setting, MAX_PATH);
			wcsrchr(setting, L'\\')[1] = 0;
			wcscat(setting, G->shaders.SHADER_CACHE_PATH);
			wcscpy(G->shaders.SHADER_CACHE_PATH, setting);
		}
		// Create directory?
		CreateDirectoryEnsuringAccess(G->shaders.SHADER_CACHE_PATH);
	}

	G->shaders.CACHE_SHADERS = GetIniBool(L"Rendering", L"cache_shaders", false, nullptr);
	G->shaders.DISABLE_REGEX_CACHE = GetIniBool(L"Rendering", L"disable_shader_regex_cache", false, nullptr);
	G->shaders.async_shader_regex = GetIniBool(L"Rendering", L"async_shader_regex", false, nullptr);
	G->resources.async_resource_load = GetIniBool(L"Rendering", L"async_resource_load", false, nullptr);

	// An unparsable value is warned about by the getter and reads as the default.
	int async_frame_budget = GetIniInt(L"Rendering", L"async_frame_budget", 0, nullptr);
	if (async_frame_budget < 0) {
		IniWarning("async_frame_budget: %d is negative, using 0 (unlimited)\n", async_frame_budget);
		async_frame_budget = 0;
	}
	G->async_apply_budget.set_limit((unsigned)async_frame_budget);

	// Read-ahead target for the packed cache blob, in bytes. 0 disables it.
	// Clamped here as well as at the read site so a bad value is rejected once, rather than silently on every read.
	int read_ahead = GetIniInt(L"Rendering", L"shader_cache_read_ahead", (int)BlobStore::read_ahead_default(), nullptr);
	if (read_ahead < 0) {
		LogWarning("shader_cache_read_ahead: %d is negative, using 0 (read-ahead off)\n", read_ahead);
		read_ahead = 0;
	}
	uint64_t clamped = BlobStore::clamp_read_ahead((uint64_t)read_ahead);
	if (clamped != (uint64_t)read_ahead)
		LogWarning("shader_cache_read_ahead: %d exceeds the %Iu byte maximum, clamping\n",
				read_ahead, BlobStore::read_ahead_max());
	G->shaders.SHADER_CACHE_READ_AHEAD = clamped;
	G->runtime.SCISSOR_DISABLE = GetIniBool(L"Rendering", L"rasterizer_disable_scissor", false, nullptr);
	G->resources.track_texture_updates = GetIniBoolOrInt(L"Rendering", L"track_texture_updates", 0, nullptr);

	if (GetIniStringAndLog(L"Rendering", L"cache_resource_data", 0, setting, MAX_PATH)) {
		if (wcscmp(setting, L"none") == 0)
			user_cache_resource_data = DataCacheBindFlags::INVALID;
		else
			user_cache_resource_data = parse_enum_option_string<const wchar_t*, DataCacheBindFlags, wchar_t*>
				(DataCacheBindFlagNames, setting, nullptr);
	}

	G->resources.track_region_hashes = GetIniBool(L"Rendering", L"track_region_hashes", false, nullptr);
	// The buffer types region hashing needs in RAM are only known once every command list is parsed.
	ClearRegionHashTypes();

	G->resources.track_implicit_index_buffers = GetIniBool(L"Rendering", L"track_implicit_index_buffers", false, nullptr);
	G->resources.allow_buffer_resize = GetIniBool(L"Rendering", L"allow_buffer_resize", true, nullptr);
	G->shaders.assemble_signature_comments = GetIniBool(L"Rendering", L"assemble_signature_comments", false, nullptr);
	G->shaders.disassemble_undecipherable_custom_data = GetIniBool(L"Rendering", L"disassemble_undecipherable_custom_data", false, nullptr);
	G->shaders.patch_cb_offsets = GetIniBool(L"Rendering", L"patch_assembly_cb_offsets", false, nullptr);
	G->shaders.recursive_include = GetIniBoolOrInt(L"Rendering", L"recursive_include", false, nullptr);
}

static void LoadExportGlobals()
{
	G->shaders.EXPORT_FIXED = GetIniBool(L"Rendering", L"export_fixed", false, nullptr);
	G->shaders.EXPORT_SHADERS = GetIniBool(L"Rendering", L"export_shaders", false, nullptr);
	G->shaders.EXPORT_HLSL = GetIniInt(L"Rendering", L"export_hlsl", 0, nullptr);
	G->shaders.EXPORT_BINARY = GetIniBool(L"Rendering", L"export_binary", false, nullptr);
	G->shaders.DumpUsage = GetIniBool(L"Rendering", L"dump_usage", false, nullptr);
}

// Cross-cluster pair: the clamp of config.IniParamsReg must run before the
// decompiler copy reads it, so both writes stay together in source order.
static void LoadIniParamGlobals()
{
	G->config.IniParamsReg = GetIniInt(L"Rendering", L"ini_params", 120, nullptr);
	G->runtime_d3d11.decompiler_settings.IniParamsReg = G->config.IniParamsReg;
	if (G->config.IniParamsReg >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) {
		IniWarningW(L"Option ini_params=%i out of range\n - [%ls]\n", G->config.IniParamsReg, INI_FILENAME);
		G->config.IniParamsReg = -1;
	}
}

// Automatic section
static void LoadDecompilerGlobals()
{
	wchar_t setting[MAX_PATH];

	G->runtime_d3d11.decompiler_settings.fixSvPosition = GetIniBool(L"Rendering", L"fix_sv_position", false, nullptr);
	G->runtime_d3d11.decompiler_settings.recompileVs = GetIniBool(L"Rendering", L"recompile_all_vs", false, nullptr);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTexture1", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *end = RightStripA(buf);
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTextureReg1 = *end; *(end - 1) = 0;
		char *start = buf; while (isspace(*start)) start++;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTexture1 = start;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTexture2", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *end = RightStripA(buf);
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTextureReg2 = *end; *(end - 1) = 0;
		char *start = buf; while (isspace(*start)) start++;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthTexture2 = start;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionTexture", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_PositionTexture = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionCalc", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_WorldPosCalc = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_Dependencies1", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.ZRepair_Dependencies1.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_Dependencies2", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.ZRepair_Dependencies2.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_InvTransform", 0, setting, MAX_PATH))
	{
		char buf[MAX_PATH];
		wcstombs(buf, setting, MAX_PATH);
		char *start = buf; while (isspace(*start)) ++start;
		while (*start)
		{
			char *end = start; while (*end != ',' && *end && *end != ' ') ++end;
			G->runtime_d3d11.decompiler_settings.InvTransforms.push_back(string(start, end));
			start = end; if (*start == ',') ++start;
		}
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTextureHash", 0, setting, MAX_PATH))
	{
		uint32_t hash;
		swscanf_s(setting, L"%08lx", &hash);
		G->resources.ZBufferHashToInject = hash;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthBuffer = !!G->resources.ZBufferHashToInject;
	}
	if (GetIniStringAndLog(L"Rendering", L"fix_BackProjectionTransform1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.BackProject_Vector1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_BackProjectionTransform2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.BackProject_Vector2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_ID1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_ID2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition1Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_MUL1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_ObjectPosition2Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ObjectPos_MUL2 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_MatrixOperand1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.MatrixPos_ID1 = readStringParameter(setting);
	if (GetIniStringAndLog(L"Rendering", L"fix_MatrixOperand1Multiplier", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.MatrixPos_MUL1 = readStringParameter(setting);
}

static void LoadCommandListGlobals()
{
	G->runtime_d3d11.constants_command_list.clear();
	G->runtime_d3d11.post_constants_command_list.clear();
}

static void LoadPresentCommandListGlobals()
{
	G->runtime_d3d11.present_command_list.clear();
	G->runtime_d3d11.post_present_command_list.clear();
}

static void LoadClearRtvCommandListGlobals()
{
	G->runtime_d3d11.clear_rtv_command_list.clear();
	G->runtime_d3d11.post_clear_rtv_command_list.clear();
}

static void LoadClearDsvCommandListGlobals()
{
	G->runtime_d3d11.clear_dsv_command_list.clear();
	G->runtime_d3d11.post_clear_dsv_command_list.clear();
}

static void LoadClearUavUintCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_uint_command_list.clear();
	G->runtime_d3d11.post_clear_uav_uint_command_list.clear();
}

static void LoadClearUavFloatCommandListGlobals()
{
	G->runtime_d3d11.clear_uav_float_command_list.clear();
	G->runtime_d3d11.post_clear_uav_float_command_list.clear();
}

// Caching a buffer type diverts every Map of it, so region hashing only caches what the loaded INIs hash.
static void apply_cache_resource_data()
{
	// A reload already holds the critical section, which is recursive;
	// the startup load does not.
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const DataCacheBindFlags before = G->resources.cache_resource_data;

	G->resources.cache_resource_data = xxmi::EffectiveCacheTypes(user_cache_resource_data,
			G->resources.track_region_hashes, RegionHashTypes());

	if (!xxmi::CacheTypesWidened(before, G->resources.cache_resource_data))
		return;

	ClearAllResourceDataCaches();
}

// The overlay is the only channel that works without a log file;
// the debugger line covers a game that is run without one shown.
static void WarnLogOpenFailed(const wchar_t *logFilename, int err)
{
	IniWarningW(L"Cannot open log file, logging disabled\n - %ls (errno %d)\n", logFilename, err);

	wchar_t debug_line[MAX_PATH + 64];
	swprintf_s(debug_line, ARRAYSIZE(debug_line), L"3DMigoto: cannot open log file %ls (errno %d)\n", logFilename, err);
	OutputDebugStringW(debug_line);
}

// The ini sections are not parsed yet, so the value goes through the shared bool parser from a one-key stand-in.
// An empty or missing value is left out: both resolve to the default.
static bool ReadEarlyIniBool(const wchar_t *section, const wchar_t *key, bool def, const wchar_t *iniFile)
{
	wchar_t value[MAX_PATH] = { 0 };
	GetPrivateProfileString(section, key, L"", value, MAX_PATH, iniFile);

	if (value[0] == L'\0')
		return def;

	RegisterIniHostPolicy();

	IniSections early_sections;
	early_sections[section].kv_map[key] = value;

	return xxmi::host::GetIniBool(early_sections, section, key, def, nullptr, false);
}

// The only place that raises gLogVerbosity: an enabled level is never visible while LogFile is null.
// The header, banner and buffering belong to opening the file, so a later level change leaves them alone.
static void ApplyLogVerbosity(LogVerbosity level, const wchar_t *logFilename, bool unbuffered)
{
	if (level == LogVerbosity::INVALID)
		level = LogVerbosity::DISABLED;

	bool opened = false;
	int unbuffered_result = 0;
	if (level != LogVerbosity::DISABLED && !LogFile)
	{
		LogFile = _wfsopen(logFilename, L"w", _SH_DENYNO);
		if (!LogFile)
		{
			WarnLogOpenFailed(logFilename, errno);
			level = LogVerbosity::DISABLED;
		}
		else
		{
			opened = true;

			// setvbuf is only defined before the first write to the stream.
			if (unbuffered)
				unbuffered_result = setvbuf(LogFile, nullptr, _IONBF, 0);
		}
	}

	// Published only after the open and setvbuf, so a thread that sees the level also sees a usable stream.
	gLogVerbosity = level;

	if (opened)
	{
		LogWarning("\nD3D11 DLL starting init - v %s - %s\n", VER_FILE_VERSION_STR, LogTime().c_str());

		wchar_t our_path[MAX_PATH], exe_path[MAX_PATH];
		GetModuleFileName(migoto_handle, our_path, MAX_PATH);
		GetModuleFileName(nullptr, exe_path, MAX_PATH);

		LogWarning("Game path: %S\n", exe_path);
		LogWarning("3DMigoto path: %S\n\n", our_path);

		LogInfoW(L"----------- " INI_FILENAME L" settings -----------\n");

		LogInfo("[Logging]\n");
		LogInfoW(L"  log_level=%ls\n", lookup_enum_name(LogVerbosityNames, gLogVerbosity));

		// Unbuffered logging removes the need for fflush calls and makes active files easy to open.
		if (unbuffered)
		{
			LogInfo("    unbuffered return: %d\n", unbuffered_result);
		}
	}

	gLogDebug = gLogVerbosity == LogVerbosity::DEBUG;
}

// The early read only sees d3dx.ini, so an included ini's override is applied here.
static void ApplyIncludedLogLevel(const wchar_t *logFilename)
{
	bool found = false;
	const LogVerbosity level = GetIniEnumClass(L"Logging", L"log_level", LogVerbosity::INVALID, &found, LogVerbosityNames);

	if (found && level != gLogVerbosity)
		ApplyLogVerbosity(level, logFilename, GetIniBool(L"Logging", L"unbuffered", false, nullptr));
}

void LoadConfigFile()
{
	wchar_t iniFile[MAX_PATH], logFilename[MAX_PATH];
	wchar_t setting[MAX_PATH];

	reload_sub_timers = ReloadSubPhaseTimers();

	setlocale(LC_CTYPE, "en_US.UTF-8");

	if (!GetModuleFileName(migoto_handle, iniFile, MAX_PATH))
		DoubleBeepExit();
	wcsrchr(iniFile, L'\\')[1] = 0;
	wcscpy(logFilename, iniFile);
	wcscat(iniFile, INI_FILENAME);
	wcscat(logFilename, L"d3d11_log.txt");
	warn_of_conflicting_d3dx(iniFile);

	// Log all settings that are _enabled_, in order, 
	// so that there is no question what settings we are using.

	// [Logging]

	LogVerbosity early_level = LogVerbosity::INVALID;

	// GetPrivateProfileString is used because we need to initialize LogFile before using GetIni* helpers.
	static wchar_t log_level[MAX_PATH] = { 0 };
	GetPrivateProfileString(L"Logging", L"log_level", L"", log_level, MAX_PATH, iniFile);
	const bool log_level_specified = log_level[0] != L'\0';

	if (log_level_specified)
	{
		// New: `log_level` takes precedence over legacy options.
		early_level = lookup_enum_val(LogVerbosityNames, static_cast<const wchar_t*>(log_level), LogVerbosity::INVALID);
	}

	if (early_level == LogVerbosity::INVALID)
	{
		// Handle legacy `calls` option.
		const bool log_calls = GetPrivateProfileInt(L"Logging", L"calls", 0, iniFile);
		if (log_calls)
		{
			early_level = LogVerbosity::INFO;  // `calls` option historically toggles logging.
		}

		// Handle legacy `debug` option.
		const bool log_debug = GetPrivateProfileInt(L"Logging", L"debug", 0, iniFile);
		if (log_debug && log_calls)  // `debug` option historically relies on `calls = 1` set.
		{
			early_level = LogVerbosity::DEBUG;
		}
	}

	// Only d3dx.ini is readable before the ini is parsed.
	// gLogVerbosity still has its old value here, which is only enabled while the file is open,
	// so the log policy behind the bool read cannot write to a null file.
	ApplyLogVerbosity(early_level, logFilename, ReadEarlyIniBool(L"Logging", L"unbuffered", false, iniFile));

	// emplace() destroys the previous timer first, so phases log back to back.
	std::optional<ScopedPhaseTimer> phase;

	phase.emplace("ini file read (d3dx.ini)");
	ParseIniFile(iniFile);
	phase.reset();

	InsertBuiltInIniSections();

	// Set the CPU affinity based upon d3dx.ini setting.  Useful for debugging and shader hunting in AC3.
	if (GetIniBool(L"Logging", L"force_cpu_affinity", false, nullptr))
	{
		const DWORD one = 0x01;
		const BOOL affinity = SetProcessAffinityMask(GetCurrentProcess(), one);
		LogInfo("    force_cpu_affinity return: %s\n", affinity ? "true" : "false");
	}

	// If specified in Logging section, wait for Attach to Debugger.
	int debugger = GetIniInt(L"Logging", L"waitfordebugger", 0, nullptr);
	if (debugger > 0)
	{
		do
		{
			Sleep(250);
		} while (!IsDebuggerPresent());
		if (debugger > 1)
			__debugbreak();
	}

	debugger = GetIniInt(L"Logging", L"crash", false, nullptr);
	if (debugger)
		install_crash_handler(debugger);

	LoadLoggingGlobals();

	// [Include]
	LogInfo("[Include]\n");

	LoadSystemInitGlobals();

	if (G->config.gConfigInitialized || !G->config.gSkipEarlyIncludesLoad) {
		phase.emplace("ini file read (includes and user config)");
		ParseIncludedIniFiles();
		// User config is loaded very last to allow it to override all other ini files.
		ParsePersistentSettings();
		phase.reset();

		ApplyIncludedLogLevel(logFilename);
	}

	phase.emplace("globals and Constants");

	// [System]
	LogInfo("[System]\n");

	// TODO: Enable this by default if wider testing goes well:
	input_settings.check_foreground_window = GetIniBool(L"System", L"check_foreground_window", false, nullptr);

	LoadSystemGlobals();

	// [Input]
	LogInfo("[Input]\n");
	RegisterIniKeyBinding(L"Input", L"toggle_input", ToggleInput, nullptr, 0, nullptr);
	const bool disable_input_initialized = input_settings.disable_scope != InputDisableScope::INVALID;
	input_settings.disable_scope = GetIniEnumClass(L"Input", L"input_disable_mode", InputDisableScope::MODS, nullptr, InputDisableScopeNames);
	if (!disable_input_initialized)
		input_settings.disable_input = !GetIniBool(L"Input", L"input", true, nullptr);

	// [Device] (DXGI parameters)
	LogInfo("[Device]\n");
	LoadDeviceGlobals();

	hide_hardware_cursor = GetIniBool(L"Device", L"hide_cursor", false, nullptr);

	// [Rendering]
	LogInfo("[Rendering]\n");

	LoadRenderingGlobals();

	LoadExportGlobals();

	LoadIniParamGlobals();

	// Automatic section
	LoadDecompilerGlobals();

	if (GetIniString(L"System", L"additional_foreground_window", nullptr, setting, MAX_PATH))
		input_settings.additional_foreground_window_title = setting;

	// [Hunting]
	ParseHuntingSection();

	// Must be done prior to parsing any command list sections, as every
	// section registered in this set will be a candidate for optimisation:
	registered_command_lists.clear();
	G->config.implicit_post_checktextureoverride_used = false;

	// Splitting the enumeration of these sections out from parsing them as
	// they can be referenced from other command list sections, keys and
	// presets (via the run command), including sections of the same type.
	// Most of the other sections don't need this so long as we parse them
	// in an appropriate order so that sections that can be referred to are
	// parsed before sections that can refer to them (e.g. Resource
	// sections are parsed before all command list sections for this
	// reason), but these are special since they can both refer to other
	// sections and be referred to by other sections, and we don't want the
	// parse order to determine if the reference will work or not.
	EnumerateCustomShaderSections();
	EnumerateExplicitCommandListSections();
	// Splitting enumeration of presets out, because [Constants] could
	// theoretically use a preset (however unlikely), but needs to be
	// parsed before presets to allocate any global variables that
	// [Preset]s may refer to:
	EnumeratePresetOverrideSections();

	// This is the only command list we permit to allocate global variables,
	// so we parse it before all other command lists, key bindings and
	// presets that may use those variables.
	ParseConstantsSection();
	phase.reset();

	// Must be done before any command lists that may refer to them:
	ParseFilterSections();

	phase.emplace("Resource sections");
	ParseResourceSections();
	phase.reset();

	ParseSoundSections();

	phase.emplace("command list sections");

	// Second pass for the Constants command list:
	LoadCommandListGlobals();
	ParseCommandList(L"Constants", &G->runtime_d3d11.constants_command_list, &G->runtime_d3d11.post_constants_command_list, nullptr);

	// Must be done after [Constants] has allocated global variables:
	RegisterPresetKeyBindings();
	ParsePresetOverrideSections();

	// Used to have to do CustomShaders before other command lists in case
	// any failed and had their sections erased, but no longer matters.
	ParseCustomShaderSections();
	ParseExplicitCommandListSections();

	phase.emplace("ShaderOverride");
	ParseShaderOverrideSections();

	phase.emplace("ShaderRegex");
	ParseShaderRegexSections();

	phase.emplace("TextureOverride");
	ParseTextureOverrideSections();
	phase.reset();

	// Build match_index_cound and match_vertex_count based cache for TextureOverride's
	if (G->resources.track_region_hashes)
		BuildTextureOverrideDrawMaps();

	phase.emplace("present and clear command lists");
	LogInfo("[Present]\n");
	LoadPresentCommandListGlobals();
	ParseCommandList(L"Present", &G->runtime_d3d11.present_command_list, &G->runtime_d3d11.post_present_command_list, nullptr);

	LogInfo("[ClearRenderTargetView]\n");
	LoadClearRtvCommandListGlobals();
	ParseCommandList(L"ClearRenderTargetView", &G->runtime_d3d11.clear_rtv_command_list, &G->runtime_d3d11.post_clear_rtv_command_list, nullptr);

	LogInfo("[ClearDepthStencilView]\n");
	LoadClearDsvCommandListGlobals();
	ParseCommandList(L"ClearDepthStencilView", &G->runtime_d3d11.clear_dsv_command_list, &G->runtime_d3d11.post_clear_dsv_command_list, nullptr);

	LogInfo("[ClearUnorderedAccessViewUint]\n");
	LoadClearUavUintCommandListGlobals();
	ParseCommandList(L"ClearUnorderedAccessViewUint", &G->runtime_d3d11.clear_uav_uint_command_list, &G->runtime_d3d11.post_clear_uav_uint_command_list, nullptr);

	LogInfo("[ClearUnorderedAccessViewFloat]\n");
	LoadClearUavFloatCommandListGlobals();
	ParseCommandList(L"ClearUnorderedAccessViewFloat", &G->runtime_d3d11.clear_uav_float_command_list, &G->runtime_d3d11.post_clear_uav_float_command_list, nullptr);
	phase.reset();

	// Every command list is parsed now, so bind flags can be resolved
	// through chains of custom resource references:
	PropagateDeferredBindFlags();
	apply_cache_resource_data();

	reload_sub_timers.Log();

	LogInfo("\n");

	if (hide_hardware_cursor)
		InstallMouseHooks(hide_hardware_cursor);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	emit_ini_warning_tone();
}

static void ResetUnknownSettingsCache()
{
	unknown_variables.clear();
	G->config.last_unknown_settings_hash = G->config.current_unknown_settings_hash;
	G->config.current_unknown_settings_hash = 0;
}

uint32_t HashUnknownSettings()
{
	uint32_t hash = 0;

	for (const auto& entry : unknown_variables)
	{
		hash = crc32c_hw(hash, entry.first.data(), entry.first.size() * sizeof(wchar_t));
		hash = crc32c_hw(hash, &entry.second, sizeof(entry.second));
	}

	return hash;
}

// Report unknown persistent variables found during the most recent config load.
static void ShowUnknownSettingsNotification()
{
	if (unknown_variables.empty())
		return;

	const auto it = unknown_variables.begin();

	const wchar_t* cleanup_message = G->config.clear_unknown_settings
		? L" Unknown settings clean-up will remove them from d3dx_user.ini on next config reload\n"
		L" To disable unknown settings clean-up, set \"clear_unknown_settings = 0\" inside d3dx.ini and restart the game\n"
		: L" Unknown settings clean-up is disabled, so they will stay in d3dx_user.ini\n"
		L" To enable unknown settings clean-up, set \"clear_unknown_settings = 1\" inside d3dx.ini and restart the game\n";

	LogOverlayW(LOG_WARNING,
		L"NOTICE: Detected %d unknown user settings in d3dx_user.ini\n"
		L" This is normal if you removed/changed any mods\n"
		L"%ls"
		L" Press %ls to reload the config now, or %ls to reset all settings to default\n"
		L" The first unrecognised entry was: \"%ls = %f\"\n",
		unknown_variables.size(),
		cleanup_message,
		user_friendly_ini_key_binding(L"Hunting", L"reload_config").c_str(),
		user_friendly_ini_key_binding(L"Hunting", L"wipe_user_config").c_str(),
		it->first.c_str(),
		it->second);

	for (auto& entry : unknown_variables)
		LogWarningW(L"Unrecognised persistent variable: %ls = %f\n", entry.first.c_str(), entry.second);
}

// Save the currently known persistent variables to d3dx_user.ini.
// Unknown variables are handled separately by HandleUnknownPersistentSettings():
// they are discovered by LoadConfigFile() after this function runs and may be
// appended back to the file separately.
bool SavePersistentSettings(bool force)
{
	G->config.gSettingsSaveTime = G->timing.gTime;

	if (!G->config.user_config_dirty && !force)
		return false;

	setlocale(LC_CTYPE, "en_US.UTF-8");

	// TODO: Ability to update existing file rather than overwriting:
	//wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"r+");
	//if (!f)

	FILE* f;
	wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"w");
	if (!f)
	{
		LogWarning("Unable to save settings in %S\n", G->config.user_config.c_str());
		setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());
		return false;
	}

	LogInfo("Saving user settings to %S\n", G->config.user_config.c_str());

	fputs("; AUTOMATICALLY GENERATED FILE - DO NOT EDIT\n"
	      ";\n"
	      "; 3DMigoto will overwrite this file whenever any persistent settings are\n"
	      "; altered by hot key or command list. Tag global variables with the \"persist\"\n"
	      "; keyword to save them in this file. Use the post keyword in the [Constants]\n"
	      "; command list if you need to do any intialisation after this file is loaded.\n"
	      ";\n"
	      "[Constants]\n", f);

	for (auto global : persistent_variables)
		fprintf_s(f, "%ls = %.9g\n", global->name.c_str(), global->fval);

	G->config.user_config_dirty = false;

	fclose(f);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	return true;
}

// Append unknown persistent variables to the user config. This is safe because
// SavePersistentSettings() rewrites the file before every config reload, so
// anything appended here is temporary: it will disappear on the next reload
// unless HandleUnknownPersistentSettings() appends it again.
bool SaveUnknownPersistentSettings()
{
	if (unknown_variables.empty())
		return false;

	setlocale(LC_CTYPE, "en_US.UTF-8");

	FILE* f;
	wfopen_ensuring_access(&f, G->config.user_config.c_str(), L"a");
	if (!f)
	{
		LogWarning("Unable to save unknown settings in %S\n", G->config.user_config.c_str());
		setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());
		return false;
	}

	LogInfo("Saving unknown user settings to %S\n", G->config.user_config.c_str());

	for (auto& entry : unknown_variables)
		fprintf_s(f, "%ls = %.9g\n", entry.first.c_str(), entry.second);

	fclose(f);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	return true;
}

// Handle unknown persistent variables discovered by LoadConfigFile().
//
// If clear_unknown_settings is disabled, unknown variables are always appended
// to d3dx_user.ini so they are permanently preserved across config reloads.
//
// If clear_unknown_settings is enabled, unknown variables are given one reload
// grace period: they are appended to d3dx_user.ini when first encountered, so
// they can become recognised after the next reload. If they are still unknown
// on that next reload, they are considered stale and are removed instead.
static void HandleUnknownPersistentSettings()
{
	if (unknown_variables.empty())
		return;

	if (!G->config.clear_unknown_settings)
	{
		// Cleanup is disabled: keep unknown settings permanently.

		// Write d3dx_user.ini only if unknown settings changed since last config reload.
		if (G->config.current_unknown_settings_hash != G->config.last_unknown_settings_hash)
		{
			// Write current persistent variables to d3dx_user.ini (purge all unknowns).
			SavePersistentSettings(true);
			// Write unknowns to d3dx_user.ini.
			SaveUnknownPersistentSettings();
		}
		ShowUnknownSettingsNotification();
		return;
	}

	// If the unknown settings have remained unchanged across a reload,
	// consider them stale and remove them.
	if (G->config.current_unknown_settings_hash == G->config.last_unknown_settings_hash)
	{
		LogOverlayW(LOG_WARNING, L"> Cleared %d unknown user settings from d3dx_user.ini\n", unknown_variables.size());
		unknown_variables.clear();
		// Write current persistent variables to d3dx_user.ini (purge all unknowns).
		SavePersistentSettings(true);
	}
	else
	{
		// First time we've seen these unknown settings: do nothing.
		// Before config reload we've already saved them to d3dx_user.ini.
		// This way they get a chance to become recognised again.
	}

	ShowUnknownSettingsNotification();
}

// Delete the entire persistent user config, including any unknown variables
// retained from previous config loads.
static void WipeUserConfig()
{
	G->config.gWipeUserConfig = false;
	G->config.user_config_dirty = false;

	unknown_variables.clear();
	G->config.current_unknown_settings_hash = 0;
	G->config.last_unknown_settings_hash = 0;

	DeleteFile(G->config.user_config.c_str());

	LogOverlayW(LOG_INFO, L"> Wiped user config file d3dx_user.ini\n");
}

static void MarkAllShadersDeferredUnprocessed()
{
	ShaderReloadMap::iterator i;

	for (i = G->shaders_d3d11.mReloadedShaders.begin(); i != G->shaders_d3d11.mReloadedShaders.end(); i++) {
		// Whenever we reload the config we clear the processed flag on
		// all auto patched shaders to ensure that they will be
		// re-patched using the current patterns in the d3dx.ini. This
		// is separate from the deferred_replacement_candidate flag,
		// which will be set in the shader reload routine for any
		// shaders that have been removed from disk, and removed from
		// any that are loaded from disk:
		i->second.deferred_replacement_processed = false;

		// A job still running was started under the old patterns:
		// let go of it so it completes into nobody and the shader is analysed again.
		i->second.regex_job.reset();
	}

	// TODO: If ShaderRegex hash is unchanged leave these shaders in place
	// and just update the ShaderOverrides & filter_index
}

void ReloadConfig(xxmi::d3d11::D3D11Device *device)
{
	ScopedPhaseTimer total_timer("total");
	std::optional<ScopedPhaseTimer> phase;

	auto start = std::chrono::high_resolution_clock::now();

	StartLogWriteTiming();

	xxmi::d3d11::D3D11Context *context = device->GetD3D11Context();

	{
		// Serialize config reload against other threads that may access the global
		// configuration state. ReloadConfig() replaces/clears many global structures,
		// so they must not be observed in a partially reloaded state.
		phase.emplace("lock wait");
		CriticalSectionGuard(&G->locks.mCriticalSection);

		phase.emplace("free and clear");

		// Clears any notices currently displayed on the overlay. This ensures
		// that any notices that haven't timed out yet (e.g. from a previous
		// failed reload attempt) are removed so that the only messages
		// displayed will be relevant to the current reload attempt.
		//
		// The shader reload is separate and will also attempt to clear old
		// notices - ClearNotices() itself will ensure that only the first one
		// of these actually takes effect in the current frame.
		ClearNotices();

		// Clear the key bindings. There may be other things that need to be
		// cleared as well, but for the sake of clarity I'd rather clear as
		// many as possible inside LoadConfigFile() where they are set.
		ClearKeyBindings();

		LogWarningW(
			L"\n\n"
			L"------------------------------------------------------------------------------------------------------\n"
			L" Reloading " INI_FILENAME L"...\n"
			L"------------------------------------------------------------------------------------------------------\n"
		);

		if (G->config.gWipeUserConfig)
			WipeUserConfig();

		G->config.gReloadConfigPending = false;
		G->config.iniParamsReserved = 0;

		// Clear active command lists set, as the pointers in this set will
		// become invalid as the config is reloaded:
		clear_command_list_profiling();

		// Reset the counters on the global parameter save area:
		OverrideSave.Reset();

		// Save both currently known and unknown persistent variables to d3dx_user.ini.
		// Result is loaded back by LoadConfigFile() as final step of includes parsing.
		if (SavePersistentSettings())
			SaveUnknownPersistentSettings();

		// Reset unknown variables map, so LoadConfigFile() could detect them from scratch.
		ResetUnknownSettingsCache();
		phase.reset();

		// Parse d3dx.ini and all includes.
		LoadConfigFile();

		G->config.current_unknown_settings_hash = HashUnknownSettings();

		setlocale(LC_CTYPE, "en_US.UTF-8");

		optimise_command_lists(device);

		phase.emplace("MarkAll");
		MarkAllShadersDeferredUnprocessed();
		phase.reset();
	}

	phase.emplace("[Constants] run");

	// Execute the [Constants] command list in the immediate context to
	// initialise iniParams and perform any other custom initialisation the
	// user may have defined:
	if (context) {
		if (G->config_d3d11.iniParams.size() != G->config.iniParamsReserved) {
			LogInfo("  Resizing IniParams from %Ii to %d\n", G->config_d3d11.iniParams.size(), G->config.iniParamsReserved);
			device->CreateIniParamResources();
			context->Bind3DMigotoResources();
		}

		context->InitIniParams();
	} else {
		// We used to use GetImmediateContext here, which would ensure
		// that the D3D11Context had been created if it didn't exist
		// for some reason, but that doesn't work in the case of
		// hooking. I'm not positive we actually needed that (and if we
		// did the [Present] command list would also be broken), so
		// rather than continue to use it, issue a warning if the
		// D3D11Context doesn't exist.
		LogOverlay(LOG_DIRE, "BUG: No D3D11Context at ReloadConfig - please report this\n");
	}
	phase.reset();

	// Handle unknown persistent variables discovered by LoadConfigFile().
	// This is done after [Constants] initialization so that the current reload
	// has fully established which variables are recognised before deciding
	// whether unknown variables should be retained or removed.
	{
		CriticalSectionGuard(&G->locks.mCriticalSection);
		HandleUnknownPersistentSettings();
	}

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	const auto stop = std::chrono::high_resolution_clock::now();
	const std::chrono::duration<float> duration = stop - start;

	LogOverlayW(LOG_INFO, L"> Reloaded config in %.3fs\n", duration.count());

	LogLogWriteTiming();

	// Disk IO, so it stays out of the reported reload time.
	// Make any deferred ShaderRegex cache metadata writes durable before the reload finishes,
	// so a subsequent (non-generation-changing) reload doesn't lose records that were still sitting in the dirty buffer:
	phase.emplace("regex and bytecode cache flush");
	if (!shader_regex_cache_flush())
		LogWarning("ShaderRegexCache: reload flush FAILED\n");
	if (!shader_bytecode_record_flush())
		LogWarning("ShaderBytecodeRecord: reload flush FAILED\n");
}
