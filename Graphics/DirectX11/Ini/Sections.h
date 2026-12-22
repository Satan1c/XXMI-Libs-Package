#pragma once

#include "Graphics/DirectX11/IniHandler.h"
#include "Script/Ini/IniDocument.h"
#include "Core/Logging/log.h"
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

void emit_ini_warning_tone();
void WarnIniParser(const std::wstring &message);
void ParseIniExcerpt(const wchar_t *excerpt);
void LogIniHostInfo(const std::wstring& message);

void RegisterIniHostPolicy();

bool get_namespaced_section_path(const wchar_t *section, wstring *ret);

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
