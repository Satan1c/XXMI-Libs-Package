#pragma once

#include "../IniHandler.h"
#include "../../../Script/Ini/IniParser.h"
#include "Core/Logging/log.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"

#include <string>
#include <unordered_set>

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

// We now emit a single warning tone after the config file is [re]loaded to get the shaderhackers attention if something needs to be addressed,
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
bool get_namespaced_section_path(const wchar_t *section, std::wstring *ret);
void WarnIniParser(const std::wstring &message);
void ParseIniExcerpt(const wchar_t *excerpt);
bool ParseFloatValue(const wchar_t* section, const wchar_t* key, const std::wstring& val, float& out, bool warn, const std::wstring* ini_namespace_override);
void LogIniHostInfo(const std::wstring& message);
void RegisterIniHostPolicy();
