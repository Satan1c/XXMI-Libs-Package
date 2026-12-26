#include "Script/Ini/IniSettings.h"

#include "Script/Expressions/ExpressionParser.h"
#include "Script/Host/IniHost.h"
#include "Core/Text.h"
#include "Common/Utf8.h"

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <iterator>
#include <optional>

namespace xxmi {

namespace {

IniSections *bound_sections = nullptr;

IniSections &sections()
{
	// Reading before the backend bound its sections finds nothing, as an empty ini would.
	static IniSections empty;

	return bound_sections ? *bound_sections : empty;
}

const IniSection *find_section(const std::wstring_view section)
{
	const auto it = sections().find(section);

	return it == sections().end() ? nullptr : &it->second;
}

const std::wstring *find_value(const std::wstring_view section, const std::wstring_view key)
{
	const IniSection *ini_section = find_section(section);
	if (!ini_section)
		return nullptr;

	const auto it = ini_section->kv_map.find(key);

	return it == ini_section->kv_map.end() ? nullptr : &it->second;
}

const std::wstring &section_namespace(const std::wstring_view section)
{
	static const std::wstring empty;

	const IniSection *ini_section = find_section(section);

	return ini_section ? ini_section->ini_namespace : empty;
}

void warn(const std::wstring &message)
{
	const host::IniHostPolicy &policy = host::GetIniHostPolicy();

	if (policy.warn)
		policy.warn(message);
}

void warn_narrow_value(const std::wstring &prefix, const std::string &value, const std::wstring &suffix)
{
	const host::IniHostPolicy &policy = host::GetIniHostPolicy();

	if (policy.warn_narrow_value)
		policy.warn_narrow_value(prefix, value, suffix);
}

void log_info(const std::wstring &message)
{
	const host::IniHostPolicy &policy = host::GetIniHostPolicy();

	if (policy.log_info)
		policy.log_info(message);
}

// The legacy readers treated these as programming errors and killed the process.
[[noreturn]] void fatal()
{
	const host::IniHostPolicy &policy = host::GetIniHostPolicy();

	if (policy.fatal)
		policy.fatal();

	std::abort();
}

void require_output(const void *ret)
{
	if (ret)
		return;

	log_info(L"BUG: Misuse of GetIniString()\n");
	fatal();
}

std::wstring text_of(const std::wstring_view view)
{
	return std::wstring(view);
}

std::wstring setting_line(const std::wstring_view key, const std::wstring &value)
{
	return L"  " + text_of(key) + L"=" + value + L"\n";
}

template <typename... Args>
std::wstring format_number(const wchar_t *format, const Args... args)
{
	wchar_t buffer[32];

	std::swprintf(buffer, std::size(buffer), format, args...);

	return buffer;
}

// Copies what fits and reports whether it all did, like wcsncpy_s(_TRUNCATE).
bool copy_truncated(wchar_t *dest, const unsigned size, const wchar_t *src)
{
	if (!size)
		fatal();

	const std::size_t length = std::wcslen(src);
	const std::size_t copied = length < size ? length : size - 1;

	std::wmemcpy(dest, src, copied);
	dest[copied] = L'\0';

	return copied == length;
}

// Indexes into the table, or nothing when the name matches no entry.
std::optional<int> parse_enum(const wchar_t *str, const wchar_t *prefix,
		const wchar_t *names[], const int names_len, const int first)
{
	std::wstring_view text = str;

	if (prefix && StartsWithNoCase(text, prefix))
		text.remove_prefix(std::wcslen(prefix));

	for (int i = first; i < names_len; i++) {
		if (WStringInsensitiveEquality{}(text, names[i]))
			return i;
	}

	return std::nullopt;
}

}

int ParseEnum(const wchar_t *str, const wchar_t *prefix,
		const wchar_t *names[], const int names_len, const int first)
{
	const std::optional<int> index = parse_enum(str, prefix, names, names_len, first);
	if (!index)
		throw EnumParseError();

	return *index;
}

void SetIniSettingsSections(IniSections &new_sections)
{
	bound_sections = &new_sections;
}

bool get_section_namespace(const wchar_t *section, std::wstring *ret)
{
	const IniSection *ini_section = find_section(section);
	if (!ini_section)
		return false;

	*ret = ini_section->ini_namespace;

	return !ret->empty();
}

void GetIniSection(IniSectionVector **key_vals, const std::wstring_view section)
{
	host::GetIniSection(sections(), key_vals, section);
}

int GetIniString(const std::wstring_view section, const std::wstring_view key,
		const wchar_t *def, wchar_t *ret, const unsigned size)
{
	if (const std::wstring *val = find_value(section, key)) {
		if (copy_truncated(ret, size, val->c_str()))
			return static_cast<int>(std::wcslen(ret));

		// Funky return code of GetPrivateProfileString, kept for existing callers.
		warn(L"\"" + text_of(key) + L"=" + *val + L"\" too long\n - [" + text_of(section) + L"]\n");
		return static_cast<int>(size) - 1;
	}

	if (!def) {
		ret[0] = L'\0';
		return 0;
	}

	// A default that does not fit is a programming error.
	if (!copy_truncated(ret, size, def))
		fatal();

	return static_cast<int>(std::wcslen(ret));
}

bool GetIniString(const std::wstring_view section, const std::wstring_view key,
		const wchar_t *def, std::wstring *ret)
{
	require_output(ret);

	const std::wstring *val = find_value(section, key);

	if (val)
		*ret = *val;
	else if (def)
		*ret = def;
	else
		ret->clear();

	return val != nullptr;
}

bool GetIniString(const std::wstring_view section, const std::wstring_view key,
		const wchar_t *def, std::string *ret)
{
	require_output(ret);

	std::wstring wret;
	const bool found = GetIniString(section, key, def, &wret);

	*ret = wide_to_utf8(wret);

	return found;
}

std::vector<std::wstring> GetIniStringMultipleKeys(const wchar_t *section, const wchar_t *key)
{
	std::vector<std::wstring> ret;
	IniSectionVector *sv = nullptr;

	GetIniSection(&sv, section);
	for (const IniLine &entry : *sv) {
		if (WStringInsensitiveEquality{}(key, entry.first))
			ret.push_back(entry.second);
	}

	return ret;
}

int GetIniStringAndLog(const std::wstring_view section, const std::wstring_view key,
		const wchar_t *def, wchar_t *ret, const unsigned size)
{
	const int rc = GetIniString(section, key, def, ret, size);

	if (rc)
		LogIniSettingValue(key, ret);

	return rc;
}

bool GetIniStringAndLog(const std::wstring_view section, const std::wstring_view key,
		const wchar_t *def, std::string *ret)
{
	const bool rc = GetIniString(section, key, def, ret);

	if (rc)
		LogIniSettingValue(key, *ret);

	return rc;
}

int GetIniInt(const std::wstring_view section, const std::wstring_view key,
		const int def, bool *found, const bool warn_on_failure)
{
	return host::GetIniInt(sections(), section, key, def, found, warn_on_failure);
}

bool GetIniBool(const std::wstring_view section, const std::wstring_view key,
		const bool def, bool *found, const bool warn_on_failure)
{
	return host::GetIniBool(sections(), section, key, def, found, warn_on_failure);
}

float GetIniFloat(const std::wstring_view section, const std::wstring_view key,
		const float def, bool *found)
{
	return host::GetIniFloat(sections(), section, key, def, found);
}

std::uint64_t GetIniHash(const wchar_t *section, const wchar_t *key, const std::uint64_t def, bool *found)
{
	std::string val;
	std::uint64_t ret = def;

	if (found)
		*found = false;

	if (!GetIniString(section, key, nullptr, &val))
		return ret;

	unsigned long long parsed = 0;
	int len = 0;

	// The scan width counts a 0x prefix, which must not take the place of two digits.
	const bool has_prefix = val.starts_with("0x") || val.starts_with("0X");
	const char *const format = has_prefix ? "%18llx%n" : "%16llx%n";

	if (ScanNumbers(val.c_str(), format, &parsed, &len) != 1 || len != static_cast<int>(val.length())) {
		warn_narrow_value(L"Hash parse error: " + text_of(key) + L"=", val,
			L"\n - [" + text_of(section) + L"] @ [" + section_namespace(section) + L"]\n");
		return def;
	}

	ret = parsed;
	if (found)
		*found = true;
	log_info(setting_line(key, format_number(L"%016llx", parsed)));

	return ret;
}

int GetIniHexString(const wchar_t *section, const wchar_t *key, const int def, bool *found)
{
	std::string val;
	int ret = def;

	if (found)
		*found = false;

	if (!GetIniString(section, key, nullptr, &val))
		return ret;

	unsigned int parsed = 0;
	int len = 0;

	if (ScanNumbers(val.c_str(), "%x%n", &parsed, &len) != 1 || len != static_cast<int>(val.length())) {
		warn_narrow_value(L"Hex string parse error: " + text_of(key) + L"=", val,
			L"\n - [" + text_of(section) + L"] @ [" + section_namespace(section) + L"]\n");
		return def;
	}

	ret = static_cast<int>(parsed);
	if (found)
		*found = true;
	log_info(setting_line(key, format_number(L"%x", parsed)));

	return ret;
}

int GetIniEnum(const wchar_t *section, const wchar_t *key, const int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], const int names_len, const int first)
{
	wchar_t val[INI_SETTINGS_BUFFER];
	int ret = def;

	if (found)
		*found = false;

	if (!GetIniString(section, key, nullptr, val, INI_SETTINGS_BUFFER))
		return ret;

	if (const std::optional<int> index = parse_enum(val, prefix, names, names_len, first)) {
		ret = *index;
		if (found)
			*found = true;
		LogIniSettingValue(key, val);
	} else {
		warn(L"Unrecognised Enum: " + text_of(key) + L"=" + val + L"\n - [" + text_of(section) + L"]\n");
	}

	return ret;
}

int GetIniBoolOrInt(const wchar_t *section, const wchar_t *key, const int def, bool *found)
{
	std::wstring value;
	bool keyword;

	// GetIniBool also evaluates numbers, and would return 1 for all but 0.
	if (GetIniString(section, key, nullptr, &value) && host::TryParseBoolKeyword(value, keyword))
		return GetIniBool(section, key, !!def, found, false);

	return GetIniInt(section, key, def, found, false);
}

int GetIniBoolIntOrEnum(const wchar_t *section, const wchar_t *key, const int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], const int names_len, const int first)
{
	std::wstring value;
	int number;
	bool tmp_found;

	// GetIniEnum would warn that a number is no enum name.
	if (GetIniString(section, key, nullptr, &value) && TryParseIntLiteral(value, number) && number >= 0 && number < names_len)
		return GetIniBoolOrInt(section, key, def, found);

	const int ret = GetIniEnum(section, key, def, &tmp_found, prefix, names, names_len, first);

	if (tmp_found && ret >= 0 && ret < names_len) {
		if (found)
			*found = tmp_found;
		return ret;
	}

	return GetIniBoolOrInt(section, key, def, found);
}

void LogIniSettingValue(const std::wstring_view key, const std::wstring &value)
{
	log_info(setting_line(key, value));
}

void LogIniSettingValue(const std::wstring_view key, const std::string &value)
{
	const host::IniHostPolicy &policy = host::GetIniHostPolicy();

	if (policy.log_narrow_setting)
		policy.log_narrow_setting(key, value);
}

void WarnUnknownIniEnum(const std::wstring_view section, const std::wstring_view key, const std::wstring &value)
{
	warn(L"Unknown Enum: " + text_of(key) + L"=" + value + L"\n - [" + text_of(section) + L"]\n");
}

void WarnUnknownIniEnum(const std::wstring_view section, const std::wstring_view key, const std::string &value)
{
	warn_narrow_value(L"Unknown Enum: " + text_of(key) + L"=", value, L"\n - [" + text_of(section) + L"]\n");
}

}
