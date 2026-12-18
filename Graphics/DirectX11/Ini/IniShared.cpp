#include "../IniHandler.h"
#include "../../../Script/Ini/IniParser.h"
#include "../../../Script/Ini/IniSettings.h"
#include "../../../Script/Ini/IniSectionRules.h"
#include "../../../Script/Ini/IniExpressions.h"
#include "../../../Script/Host/IniHost.h"
#include "../Commands/D3D11ParseEnvironment.h"

#include <algorithm>
#include <string>
#include <sstream>
#include <string_view>
#include <unordered_set>

#include "Core/Logging/log.h"
#include "../globals.h"

#include <vector>

#include "IniShared.h"

IniSections ini_sections;
std::unordered_set<wstring> recursive_includes;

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
	ParseIniPreamble,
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

void LogIniHostInfo(const std::wstring& message)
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

void RegisterIniHostPolicy()
{
	xxmi::host::SetIniHostPolicy(ini_host_policy);
	xxmi::SetIniSettingsSections(ini_sections);
}
