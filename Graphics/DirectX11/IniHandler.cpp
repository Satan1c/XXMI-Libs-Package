#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Ini/IniIncludes.h"
#include "Core/Text.h"
#include "Script/Host/IniHost.h"
#include "Platform/Windows/Os/System.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include <algorithm>
#include <string>
#include <sstream>
#include <string_view>
#include <unordered_set>
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include <vector>
#include "Graphics/DirectX11/Ini/Sections.h"
#include "Script/Ini/IncludeGlob.h"
#include <pcre2.h>
#include "Graphics/DirectX11/util.h"
#include <iterator>
#include <utility>
#include <cerrno>
#include <optional>
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "Platform/Windows/Os/cursor.h"
#include "Platform/Windows/Sound/SoundEngine.h"
#include <chrono>
#include <locale>

IniSections ini_sections;
std::unordered_set<wstring> recursive_includes;

// We now emit a single warning tone after the config file is [re]loaded to get the shaderhackers attention if something needs to be addressed,
// since their eyes may be focussed elsewhere and may miss the notification message[s].
bool ini_warned = false;

void emit_ini_warning_tone()
{
	if (!ini_warned)
		return;
	ini_warned = false;
	if (G->config.gShowWarnings)
		BeepFailure();
}

bool get_namespaced_section_path(const wchar_t *section, wstring *ret)
{
	return xxmi::get_namespaced_section_path(&ini_sections, section, ret);
}

wstring find_file_beside_ini(const wstring &namespace_path, const wchar_t *filename, const wchar_t *section)
{
	if (namespace_path.empty())
		return {};

	const wstring path = install_path({ namespace_path, filename });

	if (!xxmi::fits_path_buffer(path.size(), MAX_PATH)) {
		IniWarningW(L"Path is too long (%zu characters, the limit is %d), trying the DLL folder instead: %ls\n - [%ls]\n",
				path.size(), MAX_PATH - 1, path.c_str(), section);
		return {};
	}

	if (GetFileAttributes(path.c_str()) == INVALID_FILE_ATTRIBUTES)
		return {};

	return path;
}

void WarnIniParser(const std::wstring &message)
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

const xxmi::IniParsePolicy ini_parse_policy = {
	xxmi::get_namespaced_section_name,
	xxmi::IsCommandListSection,
	xxmi::IsRegularSection,
	xxmi::DoesSectionAllowLinesWithoutEquals,
	xxmi::whitelisted_duplicate_key,
	xxmi::get_deprecated_name,
	ParseIniPreamble,
	LogIniHostInfo,
	WarnIniParser,
};

void ParseIniExcerpt(const wchar_t *excerpt)
{
	RegisterIniHostPolicy();

	std::wistringstream stream(excerpt);

	xxmi::ParseIniStream(ini_sections, stream, nullptr, ini_parse_policy);
}

ReloadSubPhaseTimers reload_sub_timers;

const std::wstring& GetIniSectionNamespace(const wchar_t* section)
{
	const auto it = ini_sections.find(section);

	if (it != ini_sections.end() && !it->second.ini_namespace.empty())
		return it->second.ini_namespace;

	return G->config.gDefaultNamespace;
}

const std::wstring& GetIniNamespace(const wchar_t* section, const wstring* override)
{
	return override ? *override : GetIniSectionNamespace(section);
}

bool ParseFloatValue(const wchar_t* section, const wchar_t* key, const wstring& val, float& out, const bool warn, const wstring* ini_namespace_override)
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
		const wchar_t* type_name, const bool warn,
		bool& warned, bool& parsed, float& out)
{
	return xxmi::EvaluateIniExpression(xxmi::d3d11::GetD3D11ParseEnvironment(), GetIniNamespace(section, nullptr),
		section, key, value, raw, type_name, warn, warned, parsed, out, WarnIniParser);
}

static void DebugIniHost(const std::wstring& message)
{
	LogDebugW(L"%ls", message.c_str());
}

void LogIniHostInfo(const std::wstring& message)
{
	LogInfo("%S", message.c_str());
}

static void LogIniHostNarrowSetting(const std::wstring_view key, const std::string &value)
{
	LogInfo("  %.*S=%s\n", static_cast<int>(key.size()), key.data(), value.c_str());
}

static void WarnIniHostNarrowValue(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	IniWarningW(L"%ls%ls%ls", prefix.c_str(), utf8_to_wstring(value).c_str(), suffix.c_str());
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

void RegisterIniHostPolicy()
{
	xxmi::host::SetIniHostPolicy(ini_host_policy);
	xxmi::SetIniSettingsSections(ini_sections);
}

// Parse the ini file into data structures.
// We used to use the GetPrivateProfile family of Windows API calls to parse the ini file,
// but they have the disadvantage that they open and parse the whole ini file every time they are called,
// which can lead to lengthy ini files taking a long time to parse
// (e.g. Dreamfall Chapters takes around 1 minute 45).
// By reading the ini file once we can drastically reduce that time.
//
// I considered using a third party library to provide this,
// but eventually decided against it - ini files are relatively simple and easy to parse ourselves,
// and we don't strictly adhere to the ini spec,
// since we allow for repeated keys and lines without equals signs,
// and the order of lines is important in some sections.
// We could rely on the Windows APIs to provide these guarantees,
// because Microsoft is highly unlikely to change their behaviour,
// but the same cannot be said of a third party library. Therefore,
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

void ParseIniFile(const wchar_t *ini)
{
	// Every load and reload parses through here, before any settings getter runs.
	RegisterIniHostPolicy();

	ini_sections.clear();

	return ParseNamespacedIniFile(ini, nullptr);
}

static bool ReadIncludeDirectory(const wchar_t *migoto_path, const wstring &rel_path,
		const vector<pcre2_code*> &exclude, AccumulatedPhaseTimer &walk_timer, xxmi::IniDirectoryEntries &entries)
{
	const wstring search_path = wstring(migoto_path) + rel_path + L"\\*";
	LogInfo("    Searching \"%S\"\n", search_path.c_str());

	xxmi::ExcludeGlobMatchBuffers match_data(exclude);

	const AccumulatedPhaseTimer::Slice walk_slice(walk_timer);

	const bool found = EnumerateDirectoryEntries(search_path, reload_sub_timers.include_find_calls,
		[&](const wchar_t *filename, const bool directory) {
			bool excluded;
			{
				const AccumulatedPhaseTimer::Slice slice(reload_sub_timers.include_exclude_match);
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
		IniWarningW(L"Recursive include path \"%ls%ls\" not found\n", migoto_path, rel_path.c_str());

	return found;
}

static void ParseIniFilesRecursive(const wchar_t *migoto_path, const wstring &rel_path, vector<pcre2_code*> &exclude,
		AccumulatedPhaseTimer &walk_timer, const std::function<void(const wstring &)> &load_file)
{
	xxmi::WalkIncludedIniFiles(rel_path,
		[&](const wstring &path, xxmi::IniDirectoryEntries &entries) {
			return ReadIncludeDirectory(migoto_path, path, exclude, walk_timer, entries);
		},
		[&](const wstring &ini_namespace) {
			LogInfo("    Processing \"%S%S\"\n", migoto_path, ini_namespace.c_str());
			load_file(ini_namespace);
		});
}

static const wchar_t DEFAULT_USER_CONFIG[] = L"d3dx_user.ini";

static bool IsAbsoluteUserConfig(const wstring &path)
{
	return (path.size() >= 2 && path[1] == L':') || path.starts_with(L'\\');
}

static void GetUserConfigPath(const wchar_t *migoto_path)
{
	wstring rel_path;

	GetIniString(L"Include", L"user_config", DEFAULT_USER_CONFIG, &rel_path);

	// An empty value would resolve to the DLL directory:
	// the settings writer must never open or delete that as a file.
	if (rel_path.empty()) {
		LogInfo("WARNING: user_config is empty, using %S\n", DEFAULT_USER_CONFIG);
		rel_path = DEFAULT_USER_CONFIG;
	}

	if (IsAbsoluteUserConfig(rel_path))
		G->config.user_config = rel_path;
	else
		G->config.user_config = wstring(migoto_path) + rel_path;
}

void ParseIncludedIniFiles()
{
	vector<pcre2_code*> exclude;
	AccumulatedPhaseTimer walk_timer("directory walk", "directories");

	recursive_includes.clear();

	const wstring migoto_path = install_directory();

	// Grab the user_config path before the below code removes it from the ini_sections data structure:
	GetUserConfigPath(migoto_path.c_str());

	// Do this before removing [Include] from ini_sections. TODO:
	// Allow recursively included files to modify the exclude mid-recursion:
	exclude = xxmi::globbing_vector_to_regex(GetIniStringMultipleKeys(L"Include", L"exclude_recursive"),
		[](const wstring &message) { LogInfo("%S", message.c_str()); });

	xxmi::ParseIncludedIniFiles(ini_sections,
		[&](const wstring &rel_path) {
			const wstring ini_path = wstring(migoto_path) + rel_path;
			ParseNamespacedIniFile(ini_path.c_str(), &rel_path);
		},
		[&](const wstring &rel_path, const std::function<void(const wstring &)> &load_file) {
			recursive_includes.insert(rel_path);
			ParseIniFilesRecursive(migoto_path.c_str(), rel_path, exclude, walk_timer, load_file);
		},
		[](const wstring &message) { LogInfo("%S", message.c_str()); }, WarnIniParser);

	xxmi::free_globbing_vector(exclude);
	walk_timer.Log();
}

void ParsePersistentSettings()
{
	const DWORD attrib = GetFileAttributes(G->config.user_config.c_str());
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;
	ParseNamespacedIniFile(G->config.user_config.c_str(), &G->config.user_config);
}

// Settings that LoadConfigFile reads before the includes are parsed.
// [Logging] unbuffered is not one of them: it applies when an included log_level opens the log file.
static void WarnOfIncludedEarlySettings()
{
	xxmi::WarnOfIncludedKeys(ini_sections, L"Logging",
			{ L"calls", L"debug", L"force_cpu_affinity", L"waitfordebugger", L"crash", L"debug_locks", L"show_warnings" }, WarnIniParser);
	xxmi::WarnOfIncludedKeys(ini_sections, L"System",
			{ L"dll_initialization_delay", L"skip_early_includes_load", L"config_initialization_delay" }, WarnIniParser);

	// [Input] input only counts on the first load, which skips the includes unless one of these settings says otherwise.
	if (G->config.gSkipEarlyIncludesLoad && G->config.gConfigInitializationDelay >= 0)
		xxmi::WarnOfIncludedKeys(ini_sections, L"Input", { L"input" }, WarnIniParser);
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

static void warn_of_conflicting_d3dx(const wchar_t *dll_ini_path)
{
	std::wstring exe_ini_path(MAX_WIDE_PATH, L'\0');
	DWORD attrib;

	const DWORD length = GetModuleFileName(nullptr, exe_ini_path.data(), static_cast<DWORD>(exe_ini_path.size()));
	if (!length || length >= exe_ini_path.size())
		return;
	exe_ini_path.resize(length);

	const size_t last_slash = exe_ini_path.rfind(L'\\');
	if (last_slash == std::wstring::npos)
		return;
	exe_ini_path.resize(last_slash + 1);
	exe_ini_path += L"d3dx.ini";

	if (exe_ini_path == dll_ini_path)
		return;

	attrib = GetFileAttributes(exe_ini_path.c_str());
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return;

	LogOverlay(LOG_WARNING, "Detected a conflicting d3dx.ini in the game directory that is not being used.\n"
			"Using this configuration: %S\n", dll_ini_path);
}

void LoadConfigFile()
{
	reload_sub_timers = ReloadSubPhaseTimers();

	setlocale(LC_CTYPE, "en_US.UTF-8");

	if (install_directory().empty())
		DoubleBeepExit();
	const std::wstring iniFile = install_path({ INI_FILENAME });
	const std::wstring logFilename = install_path({ L"d3d11_log.txt" });
	warn_of_conflicting_d3dx(iniFile.c_str());

	// Log all settings that are _enabled_, in order, 
	// so that there is no question what settings we are using.

	// [Logging]

	LogVerbosity early_level = LogVerbosity::INVALID;

	// GetPrivateProfileString is used because we need to initialize LogFile before using GetIni* helpers.
	static wchar_t log_level[MAX_PATH] = { 0 };
	GetPrivateProfileString(L"Logging", L"log_level", L"", log_level, MAX_PATH, iniFile.c_str());
	const bool log_level_specified = log_level[0] != L'\0';

	if (log_level_specified)
	{
		// New: `log_level` takes precedence over legacy options.
		early_level = lookup_enum_val(LogVerbosityNames, static_cast<const wchar_t*>(log_level), LogVerbosity::INVALID);
	}

	if (early_level == LogVerbosity::INVALID)
	{
		// Handle legacy `calls` option.
		const bool log_calls = GetPrivateProfileInt(L"Logging", L"calls", 0, iniFile.c_str());
		if (log_calls)
		{
			early_level = LogVerbosity::INFO;  // `calls` option historically toggles logging.
		}

		// Handle legacy `debug` option.
		const bool log_debug = GetPrivateProfileInt(L"Logging", L"debug", 0, iniFile.c_str());
		if (log_debug && log_calls)  // `debug` option historically relies on `calls = 1` set.
		{
			early_level = LogVerbosity::DEBUG;
		}
	}

	// Only d3dx.ini is readable before the ini is parsed.
	// gLogVerbosity still has its old value here, which is only enabled while the file is open,
	// so the log policy behind the bool read cannot write to a null file.
	ApplyLogVerbosity(early_level, logFilename.c_str(), ReadEarlyIniBool(L"Logging", L"unbuffered", false, iniFile.c_str()));

	// emplace() destroys the previous timer first, so phases log back to back.
	std::optional<ScopedPhaseTimer> phase;

	phase.emplace("ini file read (d3dx.ini)");
	ParseIniFile(iniFile.c_str());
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
		WarnOfIncludedEarlySettings();
		// User config is loaded very last to allow it to override all other ini files.
		ParsePersistentSettings();

		ApplyIncludedLogLevel(logFilename.c_str());
		phase.reset();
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

	GetIniString(L"System", L"additional_foreground_window", nullptr, &input_settings.additional_foreground_window_title);

	// [Hunting]
	ParseHuntingSection();

	// Must be done prior to parsing any command list sections, as every
	// section registered in this set will be a candidate for optimisation:
	registered_command_lists.clear();
	G->config.implicit_post_checktextureoverride_used = false;
	G->config.game_bindings_used = false;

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
	ParseSoundSections();
	phase.reset();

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
	G->resources.track_game_bindings = G->config.game_bindings_used;
	SoundEngine::check_undecoded_sounds();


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
		L" To disable unknown settings clean-up, set \"clear_unknown_settings = 0\" inside d3dx.ini and reload the config\n"
		: L" Unknown settings clean-up is disabled, so they will stay in d3dx_user.ini\n"
		L" To enable unknown settings clean-up, set \"clear_unknown_settings = 1\" inside d3dx.ini and reload the config\n";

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

	for (const auto& entry : unknown_variables)
		LogWarningW(L"Unrecognised persistent variable: %ls = %f\n", entry.first.c_str(), entry.second);
}

// Lazy pool initialization appends to the vector from command list threads,
// so the values are copied under the lock and written without it.
static std::vector<std::pair<std::wstring, float>> SnapshotPersistentVariables()
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	std::vector<std::pair<std::wstring, float>> snapshot;
	snapshot.reserve(persistent_variables.size());

	for (const auto global : persistent_variables)
		snapshot.emplace_back(global->name, global->fval);

	return snapshot;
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

	for (const auto& [name, fval] : SnapshotPersistentVariables())
		fprintf_s(f, "%ls = %.9g\n", name.c_str(), fval);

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

	for (const auto& entry : unknown_variables)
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
	bool may_have_regex_patches = false;

	G->shaders_d3d11.retired_regex_patches.clear();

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

		if (i->second.deferred_replacement_candidate && i->second.replacement)
			may_have_regex_patches = true;
	}

	G->shaders_d3d11.may_have_regex_patches = may_have_regex_patches;

	// TODO: If ShaderRegex hash is unchanged leave these shaders in place
	// and just update the ShaderOverrides & filter_index
}

void ReloadConfig(xxmi::d3d11::D3D11Device *device)
{
	const ScopedPhaseTimer total_timer("total");
	std::optional<ScopedPhaseTimer> phase;

	const auto start = std::chrono::high_resolution_clock::now();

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
		if (!G->resources.track_game_bindings)
			context->mGameBindings.Clear();

		if (G->config_d3d11.iniParams.size() != G->config.iniParamsReserved) {
			LogInfo("  Resizing IniParams from %Ii to %d\n", G->config_d3d11.iniParams.size(), G->config.iniParamsReserved);
			device->CreateIniParamResources();
			context->Bind3DMigotoResources();
		}

		context->InitIniParams();
	} else {
		// We used to use GetImmediateContext here, which would ensure
		// that the D3D11Context had been created if it didn't exist for some reason,
		// but that doesn't work in the case of hooking. I'm not positive we actually needed that
		// (and if we did the [Present] command list would also be broken),
		// so rather than continue to use it, issue a warning if the D3D11Context doesn't exist.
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
	// so a later reload does not lose records that were still sitting in the dirty buffer:
	phase.emplace("regex cache flush");
	if (!shader_regex_cache_flush())
		LogWarning("ShaderRegexCache: reload flush FAILED\n");
}
