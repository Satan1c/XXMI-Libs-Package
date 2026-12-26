#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Host/IniHost.h"
#include "Core/ResourceRegions.h"

#include <algorithm>
#include <string>
#include <share.h>
#include <cerrno>

#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Graphics/DirectX11/util.h"
#include "Core/Text.h"
#include "Graphics/DirectX11/Shaders/ShaderCache.h"

#include <vector>

#include "Graphics/DirectX11/Ini/Sections.h"

// Loaders below are called from LoadConfigFile() exactly where their block sits in the original loading order;
// non-global statements (logging, INI parsing, key bindings, orchestration) stay in LoadConfigFile.

void LoadLoggingGlobals()
{
	if (GetIniBool(L"Logging", L"debug_locks", false, nullptr))
		enable_lock_dependency_checks();

	G->config.gShowWarnings = GetIniBool(L"Logging", L"show_warnings", true, nullptr);
}

void LoadSystemInitGlobals()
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
void LoadSystemGlobals()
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

void LoadDeviceGlobals()
{
	G->config.SCREEN_WIDTH = GetIniInt(L"Device", L"width", -1, nullptr);
	G->config.SCREEN_HEIGHT = GetIniInt(L"Device", L"height", -1, nullptr);
	G->config.SCREEN_REFRESH = GetIniInt(L"Device", L"refresh_rate", -1, nullptr);

	G->config.SCREEN_FULLSCREEN = GetIniInt(L"Device", L"full_screen", -1, nullptr);
	RegisterIniKeyBinding(L"Device", L"toggle_full_screen", ToggleFullScreen, nullptr, 0, nullptr);
	RegisterIniKeyBinding(L"Device", L"force_full_screen_on_key", ForceFullScreen, nullptr, 0, nullptr);
	G->runtime.mResolutionInfo.from = GetIniEnumClass(L"Device", L"get_resolution_from", GetResolutionFrom::INVALID, nullptr, GetResolutionFromNames);
}

// Room for the file names the shader code appends to these directories.
static constexpr size_t SHADER_FILE_NAME_RESERVE = 48;

// Relative values are placed under the install directory.
// Returns an empty path for a missing key and for a value that is empty or too long.
static wstring ReadDirectorySetting(const wchar_t *key)
{
	wstring value;

	if (!GetIniString(L"Rendering", key, nullptr, &value))
		return {};

	xxmi::LogIniSettingValue(key, value);

	wstring directory(xxmi::trim_trailing_spaces(value));
	if (directory.empty()) {
		LogOverlayW(LOG_WARNING, L"[Rendering] %ls is empty, ignoring it\n", key);
		return {};
	}

	if ((directory.size() < 2 || directory[1] != L':') && directory[0] != L'\\')
		directory = install_path({ directory });

	if (!check_path_length(directory, key, SHADER_FILE_NAME_RESERVE))
		return {};

	return directory;
}

// An unusable value leaves the directory unset, so a key removed before a reload does not keep its old one.
static void LoadDirectorySetting(const wchar_t *key, wchar_t (&dest)[PATH_CAPACITY])
{
	const wstring directory = ReadDirectorySetting(key);

	wcscpy_s(dest, directory.c_str());
	if (!directory.empty())
		CreateDirectoryEnsuringAccess(dest);
}

// Read-ahead target for the packed cache blob, in bytes. 0 disables it.
// Clamped here as well as at the read site so a bad value is rejected once, rather than silently on every read.
static void LoadShaderCacheReadAhead()
{
	int read_ahead = GetIniInt(L"Rendering", L"shader_cache_read_ahead", static_cast<int>(BlobStore::read_ahead_default()), nullptr);

	if (read_ahead < 0) {
		LogWarning("shader_cache_read_ahead: %d is negative, using 0 (read-ahead off)\n", read_ahead);
		read_ahead = 0;
	}

	const uint64_t clamped = BlobStore::clamp_read_ahead(static_cast<uint64_t>(read_ahead));

	if (clamped != static_cast<uint64_t>(read_ahead))
		LogWarning("shader_cache_read_ahead: %d exceeds the %Iu byte maximum, clamping\n",
				read_ahead, BlobStore::read_ahead_max());
	G->shaders.SHADER_CACHE_READ_AHEAD = clamped;
}

// An unparsable value is warned about by the getter and reads as the default.
static void LoadAsyncFrameBudget()
{
	int async_frame_budget = GetIniInt(L"Rendering", L"async_frame_budget", 0, nullptr);

	if (async_frame_budget < 0) {
		IniWarning("async_frame_budget: %d is negative, using 0 (unlimited)\n", async_frame_budget);
		async_frame_budget = 0;
	}

	G->async_apply_budget.set_limit(static_cast<unsigned>(async_frame_budget));
}

// What the user wrote in cache_resource_data, kept apart from the types region hashing adds on top.
static DataCacheBindFlags user_cache_resource_data = DataCacheBindFlags::INVALID;

// Cross-cluster loader: the one place a loader interleaves shaders, resources and runtime writes.
// Source order is preserved on purpose,
// so the writes keep their original positions among each other rather than grouping per cluster.
void LoadRenderingGlobals()
{
	wchar_t setting[MAX_PATH];

	G->resources.shader_hash_type = GetIniEnumClass(L"Rendering", L"shader_hash", ShaderHashType::FNV, nullptr, ShaderHashNames);
	G->resources.texture_hash_version = GetIniInt(L"Rendering", L"texture_hash", 0, nullptr);

	G->resources.dhash_mip_size = GetIniInt(L"Rendering", L"dhash_mip_size", 256, nullptr);
	G->resources.dhash_allow_rehash = GetIniBool(L"Rendering", L"dhash_allow_rehash", false, nullptr);

	LoadDirectorySetting(L"override_directory", G->shaders.SHADER_PATH);
	{
		const ScopedPhaseTimer index_timer("ShaderFixes index");

		RebuildShaderFixesIndex();
	}

	LoadDirectorySetting(L"cache_directory", G->shaders.SHADER_CACHE_PATH);

	G->shaders.CACHE_SHADERS = GetIniBool(L"Rendering", L"cache_shaders", false, nullptr);
	G->shaders.DISABLE_REGEX_CACHE = GetIniBool(L"Rendering", L"disable_shader_regex_cache", false, nullptr);

	LoadShaderCacheReadAhead();

	G->runtime.SCISSOR_DISABLE = GetIniBool(L"Rendering", L"rasterizer_disable_scissor", false, nullptr);
	G->resources.track_texture_updates = GetIniBoolOrInt(L"Rendering", L"track_texture_updates", 0, nullptr);
	// Any number but 0 and 2 means on, and the code tests for that as 1.
	if (G->resources.track_texture_updates != 0 && G->resources.track_texture_updates != 2)
		G->resources.track_texture_updates = 1;

	user_cache_resource_data = DataCacheBindFlags::INVALID;
	if (GetIniStringAndLog(L"Rendering", L"cache_resource_data", 0, setting, MAX_PATH)) {
		if (_wcsicmp(setting, L"none") == 0)
			user_cache_resource_data = DataCacheBindFlags::INVALID;
		else
			user_cache_resource_data = parse_enum_option_string<const wchar_t*, DataCacheBindFlags, wchar_t*>
				(DataCacheBindFlagNames, setting, nullptr);
	}

	G->resources.track_region_hashes = GetIniBool(L"Rendering", L"track_region_hashes", false, nullptr);
	// The buffer types region hashing needs in RAM are only known once every command list is parsed.
	ClearRegionHashTypes();

	G->shaders.async_shader_regex = GetIniBool(L"Rendering", L"async_shader_regex", false, nullptr);
	G->resources.async_resource_load = GetIniBool(L"Rendering", L"async_resource_load", false, nullptr);

	LoadAsyncFrameBudget();

	G->resources.track_implicit_index_buffers = GetIniBool(L"Rendering", L"track_implicit_index_buffers", false, nullptr);
	G->resources.allow_buffer_resize = GetIniBool(L"Rendering", L"allow_buffer_resize", true, nullptr);
	G->shaders.assemble_signature_comments = GetIniBool(L"Rendering", L"assemble_signature_comments", false, nullptr);
	G->shaders.disassemble_undecipherable_custom_data = GetIniBool(L"Rendering", L"disassemble_undecipherable_custom_data", false, nullptr);
	G->shaders.patch_cb_offsets = GetIniBool(L"Rendering", L"patch_assembly_cb_offsets", false, nullptr);
	G->shaders.recursive_include = GetIniBoolOrInt(L"Rendering", L"recursive_include", false, nullptr);
}

void LoadExportGlobals()
{
	G->shaders.EXPORT_FIXED = GetIniBool(L"Rendering", L"export_fixed", false, nullptr);
	G->shaders.EXPORT_SHADERS = GetIniBool(L"Rendering", L"export_shaders", false, nullptr);
	G->shaders.EXPORT_HLSL = GetIniInt(L"Rendering", L"export_hlsl", 0, nullptr);
	G->shaders.EXPORT_BINARY = GetIniBool(L"Rendering", L"export_binary", false, nullptr);
	G->shaders.DumpUsage = GetIniBool(L"Rendering", L"dump_usage", false, nullptr);
}

// Cross-cluster pair: the clamp of config.IniParamsReg must run before the decompiler copy reads it,
// so both writes stay together in source order.
void LoadIniParamGlobals()
{
	G->config.IniParamsReg = GetIniInt(L"Rendering", L"ini_params", 120, nullptr);
	if (G->config.IniParamsReg >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) {
		IniWarningW(L"Option ini_params=%i out of range\n - [%ls]\n", G->config.IniParamsReg, INI_FILENAME);
		G->config.IniParamsReg = -1;
	}
	G->runtime_d3d11.decompiler_settings.IniParamsReg = G->config.IniParamsReg;
}

// wcstombs leaves the buffer without a terminator when the text fills it, and unwritten on a conversion error.
static std::string NarrowSetting(const wchar_t *setting)
{
	char buf[MAX_PATH] = {};
	wcstombs(buf, setting, MAX_PATH - 1);
	return buf;
}

// The value is a texture name, one separator character and a register letter, like "rt.x".
static void ReadDepthTextureSetting(const wchar_t *key, const wchar_t *setting, std::string *texture, char *reg)
{
	std::string text = NarrowSetting(setting);
	while (!text.empty() && isspace(static_cast<unsigned char>(text.back())))
		text.pop_back();

	if (text.size() < 2) {
		IniWarningW(L"Unrecognised %ls=%ls, expected a texture name and a register\n", key, setting);
		return;
	}

	*reg = text.back();
	text.resize(text.size() - 2);

	size_t first = 0;
	while (first < text.size() && isspace(static_cast<unsigned char>(text[first])))
		++first;
	*texture = text.substr(first);
}

// The readers below return the default for a missing key, so a key removed before a reload does not keep its old value.
static std::vector<std::string> read_decompiler_name_list(const wchar_t *key)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return {};

	return xxmi::split_name_list(NarrowSetting(setting));
}

static std::string read_decompiler_text(const wchar_t *key)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return {};

	return readStringParameter(setting);
}

// The last character of the value is the register, the rest is the texture name.
static void read_zrepair_depth_texture(const wchar_t *key, std::string &texture, char &reg)
{
	wchar_t setting[MAX_PATH];

	texture.clear();
	reg = '\0';

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return;

	ReadDepthTextureSetting(key, setting, &texture, &reg);
}

static uint32_t read_zrepair_depth_texture_hash()
{
	const wchar_t *key = L"fix_ZRepair_DepthTextureHash";
	wchar_t setting[MAX_PATH];
	uint32_t hash = 0;
	int length = 0;

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return 0;

	// The scan width counts a 0x prefix, which must not take the place of two digits.
	const bool has_prefix = !_wcsnicmp(setting, L"0x", 2);
	const wchar_t *const format = has_prefix ? L"%10x%n" : L"%8x%n";

	if (xxmi::ScanNumbers(setting, format, &hash, &length) != 1 || setting[length] != L'\0') {
		IniWarningW(L"Unrecognised %ls=%ls, expected a texture hash\n", key, setting);
		return 0;
	}

	return hash;
}

static void LoadZRepairGlobals()
{
	auto &settings = G->runtime_d3d11.decompiler_settings;

	read_zrepair_depth_texture(L"fix_ZRepair_DepthTexture1", settings.ZRepair_DepthTexture1, settings.ZRepair_DepthTextureReg1);
	read_zrepair_depth_texture(L"fix_ZRepair_DepthTexture2", settings.ZRepair_DepthTexture2, settings.ZRepair_DepthTextureReg2);

	settings.ZRepair_ZPosCalc1 = read_decompiler_text(L"fix_ZRepair_ZPosCalc1");
	settings.ZRepair_ZPosCalc2 = read_decompiler_text(L"fix_ZRepair_ZPosCalc2");
	settings.ZRepair_PositionTexture = read_decompiler_text(L"fix_ZRepair_PositionTexture");
	settings.ZRepair_WorldPosCalc = read_decompiler_text(L"fix_ZRepair_PositionCalc");

	settings.ZRepair_Dependencies1 = read_decompiler_name_list(L"fix_ZRepair_Dependencies1");
	settings.ZRepair_Dependencies2 = read_decompiler_name_list(L"fix_ZRepair_Dependencies2");

	G->resources.ZBufferHashToInject = read_zrepair_depth_texture_hash();
	settings.ZRepair_DepthBuffer = !!G->resources.ZBufferHashToInject;
}

static void notice_removed_setting(const wchar_t *key)
{
	LogOverlayW(LOG_NOTICE, L"NOTICE: [Rendering] %ls is no longer supported, ignoring it\n", key);
}

// These settings patched decompiled shaders to read StereoParams, which the DLL no longer binds.
static void notice_removed_stereo_settings()
{
	// Every d3dx.ini shipped before the removal has fix_sv_position = 0, which asks for nothing.
	if (GetIniBool(L"Rendering", L"fix_sv_position", false, nullptr))
		notice_removed_setting(L"fix_sv_position");

	for (const wchar_t *key : {
			L"fix_InvTransform",
			L"fix_ObjectPosition1", L"fix_ObjectPosition1Multiplier",
			L"fix_ObjectPosition2", L"fix_ObjectPosition2Multiplier",
			L"fix_MatrixOperand1", L"fix_MatrixOperand1Multiplier" }) {
		wstring value;

		GetIniString(L"Rendering", key, nullptr, &value);
		if (!value.empty())
			notice_removed_setting(key);
	}
}

// Automatic section
void LoadDecompilerGlobals()
{
	G->runtime_d3d11.decompiler_settings.recompileVs = GetIniBool(L"Rendering", L"recompile_all_vs", false, nullptr);

	LoadZRepairGlobals();

	G->runtime_d3d11.decompiler_settings.BackProject_Vector1 = read_decompiler_text(L"fix_BackProjectionTransform1");
	G->runtime_d3d11.decompiler_settings.BackProject_Vector2 = read_decompiler_text(L"fix_BackProjectionTransform2");

	notice_removed_stereo_settings();
}

// The overlay is the only channel that works without a log file;
// the debugger line covers a game that is run without one shown.
static void WarnLogOpenFailed(const wchar_t *logFilename, const int err)
{
	IniWarningW(L"Cannot open log file, logging disabled\n - %ls (errno %d)\n", logFilename, err);

	wchar_t debug_line[MAX_PATH + 64];
	swprintf_s(debug_line, ARRAYSIZE(debug_line), L"3DMigoto: cannot open log file %ls (errno %d)\n", logFilename, err);
	OutputDebugStringW(debug_line);
}

// The ini sections are not parsed yet, so the value goes through the shared bool parser from a one-key stand-in.
// An empty or missing value is left out: both resolve to the default.
bool ReadEarlyIniBool(const wchar_t *section, const wchar_t *key, const bool def, const wchar_t *iniFile)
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
void ApplyLogVerbosity(LogVerbosity level, const wchar_t *logFilename, bool unbuffered)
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
void ApplyIncludedLogLevel(const wchar_t *logFilename)
{
	bool found = false;
	const LogVerbosity level = GetIniEnumClass(L"Logging", L"log_level", LogVerbosity::INVALID, &found, LogVerbosityNames);

	if (found && level != gLogVerbosity)
		ApplyLogVerbosity(level, logFilename, GetIniBool(L"Logging", L"unbuffered", false, nullptr));
}

// Caching a buffer type diverts every Map of it, so region hashing only caches what the loaded INIs hash.
void apply_cache_resource_data()
{
	// A reload already holds the critical section, which is recursive;
	// the startup load does not.
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const DataCacheBindFlags before = G->resources.cache_resource_data;

	G->resources.cache_resource_data = xxmi::EffectiveCacheTypes(user_cache_resource_data,
			G->resources.track_region_hashes, RegionHashTypes());

	// A dropped type keeps its data but stops being updated, and an added one may hold data from before it was dropped:
	if (before == G->resources.cache_resource_data)
		return;

	ClearAllResourceDataCaches();
}
