#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniSettings.h"
#include "Script/Host/IniHost.h"

#include <algorithm>
#include <string>
#include <share.h>
#include <cerrno>

#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"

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

	G->runtime.SCISSOR_DISABLE = GetIniBool(L"Rendering", L"rasterizer_disable_scissor", false, nullptr);
	G->resources.track_texture_updates = GetIniBoolOrInt(L"Rendering", L"track_texture_updates", 0, nullptr);

	if (GetIniStringAndLog(L"Rendering", L"cache_resource_data", 0, setting, MAX_PATH)) {
		if (wcscmp(setting, L"none") == 0)
			G->resources.cache_resource_data = DataCacheBindFlags::INVALID;
		else
			G->resources.cache_resource_data = parse_enum_option_string<const wchar_t*, DataCacheBindFlags, wchar_t*>
				(DataCacheBindFlagNames, setting, nullptr);
	}

	G->resources.track_region_hashes = GetIniBool(L"Rendering", L"track_region_hashes", false, nullptr);
	// Force enable IB and VB data caching, since efficient region hashing requires data to be in RAM.
	if (G->resources.track_region_hashes) {
		G->resources.cache_resource_data |= DataCacheBindFlags::INDEX_BUFFER;
		G->resources.cache_resource_data |= DataCacheBindFlags::VERTEX_BUFFER;
		// CB caching is not really required, but lets keep it there until everyone gets updated EFMI and XXMI Launcher.
		G->resources.cache_resource_data |= DataCacheBindFlags::CONSTANT_BUFFER;  // TODO: Remove after a grace period.
	}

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
	G->runtime_d3d11.decompiler_settings.IniParamsReg = G->config.IniParamsReg;
	if (G->config.IniParamsReg >= D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT) {
		IniWarningW(L"Option ini_params=%i out of range\n - [%ls]\n", G->config.IniParamsReg, INI_FILENAME);
		G->config.IniParamsReg = -1;
	}
}

// Parses "name1,name2 ..." the way the decompiler settings take dependency lists.
static void read_decompiler_name_list(const wchar_t *key, std::vector<std::string> &names)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return;

	char buf[MAX_PATH];
	wcstombs(buf, setting, MAX_PATH);

	char *start = buf; while (isspace(*start)) ++start;

	while (*start)
	{
		char *end = start; while (*end != ',' && *end && *end != ' ') ++end;

		names.push_back(string(start, end));
		start = end; if (*start == ',') ++start;
	}
}

// The last character of the value is the register, the rest is the texture name.
static void read_zrepair_depth_texture(const wchar_t *key, std::string &texture, char &reg)
{
	wchar_t setting[MAX_PATH];

	if (!GetIniStringAndLog(L"Rendering", key, 0, setting, MAX_PATH))
		return;

	char buf[MAX_PATH];
	wcstombs(buf, setting, MAX_PATH);
	char *end = RightStripA(buf);
	reg = *end; *(end - 1) = 0;
	char *start = buf; while (isspace(*start)) start++;
	texture = start;
}

static void LoadZRepairGlobals()
{
	wchar_t setting[MAX_PATH];
	auto &settings = G->runtime_d3d11.decompiler_settings;

	read_zrepair_depth_texture(L"fix_ZRepair_DepthTexture1", settings.ZRepair_DepthTexture1, settings.ZRepair_DepthTextureReg1);
	read_zrepair_depth_texture(L"fix_ZRepair_DepthTexture2", settings.ZRepair_DepthTexture2, settings.ZRepair_DepthTextureReg2);

	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc1", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc1 = readStringParameter(setting);

	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_ZPosCalc2", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_ZPosCalc2 = readStringParameter(setting);

	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionTexture", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_PositionTexture = readStringParameter(setting);

	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_PositionCalc", 0, setting, MAX_PATH))
		G->runtime_d3d11.decompiler_settings.ZRepair_WorldPosCalc = readStringParameter(setting);

	read_decompiler_name_list(L"fix_ZRepair_Dependencies1", settings.ZRepair_Dependencies1);
	read_decompiler_name_list(L"fix_ZRepair_Dependencies2", settings.ZRepair_Dependencies2);
	read_decompiler_name_list(L"fix_InvTransform", settings.InvTransforms);

	if (GetIniStringAndLog(L"Rendering", L"fix_ZRepair_DepthTextureHash", 0, setting, MAX_PATH))
	{
		uint32_t hash;

		swscanf_s(setting, L"%08lx", &hash);
		G->resources.ZBufferHashToInject = hash;
		G->runtime_d3d11.decompiler_settings.ZRepair_DepthBuffer = !!G->resources.ZBufferHashToInject;
	}
}

// Automatic section
void LoadDecompilerGlobals()
{
	wchar_t setting[MAX_PATH];

	G->runtime_d3d11.decompiler_settings.fixSvPosition = GetIniBool(L"Rendering", L"fix_sv_position", false, nullptr);
	G->runtime_d3d11.decompiler_settings.recompileVs = GetIniBool(L"Rendering", L"recompile_all_vs", false, nullptr);

	LoadZRepairGlobals();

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
