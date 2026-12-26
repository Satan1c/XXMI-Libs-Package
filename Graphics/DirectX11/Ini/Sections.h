#pragma once

#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniDocument.h"
#include "Core/Logging/log.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include <string>
#include <unordered_set>
#include "Graphics/DirectX11/Commands/CommandList.h"

#define INI_FILENAME L"d3dx.ini"

using xxmi::WStringInsensitiveLess;
using xxmi::IniLine;
using xxmi::IniSection;
using xxmi::IniSections;
using xxmi::IniSectionSet;
using xxmi::IniSectionMap;
using xxmi::prefix_upper_bound;
using xxmi::IsCommandListSection;

extern IniSections ini_sections;
extern std::unordered_set<std::wstring> recursive_includes;

// We now emit a single warning tone after the config file is [re]loaded to get the shaderhackers attention,
// if something needs to be addressed,
// since their eyes may be focussed elsewhere and may miss the notification message[s].
extern bool ini_warned;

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

extern const xxmi::IniParsePolicy ini_parse_policy;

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

extern ReloadSubPhaseTimers reload_sub_timers;

void emit_ini_warning_tone();
void WarnIniParser(const std::wstring &message);
void ParseIniExcerpt(const wchar_t *excerpt);
void LogIniHostInfo(const std::wstring& message);

void RegisterIniHostPolicy();

bool get_namespaced_section_path(const wchar_t *section, wstring *ret);
// The file in the directory of its ini, or empty if it is not there or the path is too long.
wstring find_file_beside_ini(const wstring &namespace_path, const wchar_t *filename, const wchar_t *section);

bool ParseFloatValue(const wchar_t* section, const wchar_t* key, const wstring& val, float& out, bool warn = true, const wstring* ini_namespace_override = nullptr);

void ParseIniFile(const wchar_t *ini);
void ParseIncludedIniFiles();
void ParsePersistentSettings();

bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, std::wstring *rhs, std::wstring *raw_line,
		CommandList *command_list, CommandList *explicit_command_list,
		CommandList *pre_command_list, CommandList *post_command_list,
		const std::wstring *ini_namespace);
bool ParseCommandListLine(const wchar_t *ini_section,
		const wchar_t *lhs, const wchar_t *rhs, std::wstring *raw_line,
		CommandList *command_list, const std::wstring *ini_namespace);
void ParseCommandList(const wchar_t *id,
		CommandList *pre_command_list, CommandList *post_command_list,
		const wchar_t *whitelist[], bool register_command_lists=true);
void ParseConstantsSection();
void EnumerateCustomShaderSections();
void ParseCustomShaderSections();
void EnumerateExplicitCommandListSections();
void ParseExplicitCommandListSections();
void LoadCommandListGlobals();
void LoadPresentCommandListGlobals();
void LoadClearRtvCommandListGlobals();
void LoadClearDsvCommandListGlobals();
void LoadClearUavUintCommandListGlobals();
void LoadClearUavFloatCommandListGlobals();

void RegisterPresetKeyBindings();
void EnumeratePresetOverrideSections();
void ParsePresetOverrideSections();
void ToggleFullScreen(void *private_data);
void ForceFullScreen(void *private_data);

void ParseBlendState(CustomShader *shader, const wchar_t *section);
void ParseDepthStencilState(CustomShader *shader, const wchar_t *section);
void ParseRSState(CustomShader *shader, const wchar_t *section);
void ParseTopology(CustomShader *shader, const wchar_t *section);
void ParseSamplerState(CustomShader *shader, const wchar_t *section);

void ParseResourceSections();
void ParseSoundSections();
void ParseFilterSections();

void LoadLoggingGlobals();
void LoadSystemInitGlobals();
void LoadSystemGlobals();
void LoadDeviceGlobals();
void LoadRenderingGlobals();
void LoadExportGlobals();
void LoadIniParamGlobals();
void LoadDecompilerGlobals();
bool ReadEarlyIniBool(const wchar_t *section, const wchar_t *key, bool def, const wchar_t *iniFile);
void ApplyLogVerbosity(LogVerbosity level, const wchar_t *logFilename, bool unbuffered);
void ApplyIncludedLogLevel(const wchar_t *logFilename);
void apply_cache_resource_data();

void ParseShaderOverrideSections();
void ParseShaderRegexSections();

void ParseTextureOverrideSections();
void BuildTextureOverrideDrawMaps();
