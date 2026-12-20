#pragma once

#include "Script/Ini/IniDocument.h"
#include "Common/EnumName.h"
#include <cstddef>
#include <cstdint>
#include <exception>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace xxmi {

// Size of the fixed buffers the legacy readers filled (the Win32 MAX_PATH).
constexpr std::size_t INI_SETTINGS_BUFFER = 260;

// The readers below look values up in the sections bound here;
// the backend binds its loaded sections before it parses an ini file.
// Until then they read an empty document.
// Callers that parse enum-like values outside an ini key catch this.
class EnumParseError : public std::exception {};

int ParseEnum(const wchar_t *str, const wchar_t *prefix,
		const wchar_t *names[], int names_len, int first);

void SetIniSettingsSections(IniSections &sections);

// Resolves the namespace a loaded section came from;
// false when the section is unknown or has none.
bool get_section_namespace(const wchar_t *section, std::wstring *ret);

void GetIniSection(IniSectionVector **key_vals, std::wstring_view section);

// Emulates the old GetPrivateProfileString API. Does not log the value.
int GetIniString(std::wstring_view section, std::wstring_view key, const wchar_t *def,
		wchar_t *ret, unsigned size);
// Fills out a std::wstring without a length limit and returns whether the key was present.
bool GetIniString(std::wstring_view section, std::wstring_view key, const wchar_t *def, std::wstring *ret);
// Fills out a std::string with the value as UTF-8 and returns whether the key was present.
// Every byte of a non-ASCII character is >= 0x80, so it never reads as an ASCII digit or keyword.
bool GetIniString(std::wstring_view section, std::wstring_view key, const wchar_t *def, std::string *ret);

// For sections that allow the same key to be used multiple times with different values,
// fills out a vector with all values of the key.
std::vector<std::wstring> GetIniStringMultipleKeys(const wchar_t *section, const wchar_t *key);

int GetIniStringAndLog(std::wstring_view section, std::wstring_view key,
		const wchar_t *def, wchar_t *ret, unsigned size);
bool GetIniStringAndLog(std::wstring_view section, std::wstring_view key,
		const wchar_t *def, std::string *ret);

int GetIniInt(std::wstring_view section, std::wstring_view key, int def, bool *found, bool warn = true);
bool GetIniBool(std::wstring_view section, std::wstring_view key, bool def, bool *found, bool warn = true);
float GetIniFloat(std::wstring_view section, std::wstring_view key, float def, bool *found);

std::uint64_t GetIniHash(const wchar_t *section, const wchar_t *key, std::uint64_t def, bool *found);
int GetIniHexString(const wchar_t *section, const wchar_t *key, int def, bool *found);

int GetIniEnum(const wchar_t *section, const wchar_t *key, int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], int names_len, int first);

// For options that used to be booleans and are now integers:
// boolean values keep returning 0/1 and integers return the integer value.
int GetIniBoolOrInt(const wchar_t *section, const wchar_t *key, int def, bool *found);

// For options that used to be booleans or integers and are now enums:
// boolean values keep returning 0/1, integers return the integer value
// (provided it is within the range of the enum), otherwise the enum is used.
int GetIniBoolIntOrEnum(const wchar_t *section, const wchar_t *key, int def, bool *found,
		const wchar_t *prefix, const wchar_t *names[], int names_len, int first);

// Diagnostics shared by the GetIniEnumClass templates.
void LogIniSettingValue(std::wstring_view key, const std::wstring &value);
void LogIniSettingValue(std::wstring_view key, const std::string &value);
void WarnUnknownIniEnum(std::wstring_view section, std::wstring_view key, const std::wstring &value);
void WarnUnknownIniEnum(std::wstring_view section, std::wstring_view key, const std::string &value);

// Wide-name tables read through a fixed buffer, so values have a character limit.
template <class T>
T GetIniEnumClassWide(const std::wstring_view section, const std::wstring_view key, const T def, bool *found,
		EnumName_t<const wchar_t *, T> const *enum_names)
{
	wchar_t val[INI_SETTINGS_BUFFER];
	T ret = def;
	bool tmp_found;

	if (found)
		*found = false;

	if (GetIniString(section, key, nullptr, val, INI_SETTINGS_BUFFER)) {
		ret = core::lookup_enum_val<const wchar_t *, T>(enum_names, val, def, &tmp_found);
		if (tmp_found) {
			if (found)
				*found = tmp_found;
			LogIniSettingValue(key, val);
		} else {
			WarnUnknownIniEnum(section, key, val);
		}
	}

	return ret;
}

// Narrow-name tables read without a character limit.
template <class T>
T GetIniEnumClassNarrow(const std::wstring_view section, const std::wstring_view key, const T def, bool *found,
		EnumName_t<const char *, T> const *enum_names)
{
	std::string val;
	T ret = def;
	bool tmp_found;

	if (found)
		*found = false;

	if (GetIniString(section, key, nullptr, &val)) {
		ret = core::lookup_enum_val<const char *, T>(enum_names, val.c_str(), def, &tmp_found);
		if (tmp_found) {
			if (found)
				*found = tmp_found;
			LogIniSettingValue(key, val);
		} else {
			WarnUnknownIniEnum(section, key, val);
		}
	}

	return ret;
}

template <class T1, class T>
T GetIniEnumClass(const std::wstring_view section, const std::wstring_view key, const T def, bool *found,
		EnumName_t<T1, T> const *enum_names)
{
	if constexpr (std::is_same_v<T1, const wchar_t *>)
		return GetIniEnumClassWide<T>(section, key, def, found, enum_names);
	else
		return GetIniEnumClassNarrow<T>(section, key, def, found, enum_names);
}

}

namespace xxmi {

// Parses an option string of names given by enum_names.
// The enum used with this function should have an INVALID entry, other flags declared as powers of two,
// and the SENSIBLE_ENUM macro used to enable the bitwise and logical operators.
// As above, the EnumName_t list must be terminated with {nullptr, 0}
//
// If you wish to parse an option string that contains exactly one unrecognised argument,
// provide a pointer to a pointer in the 'unrecognised' field and the unrecognised option will be returned.
// Multiple unrecognised options are still considered errors.
template <class T1, class T2, class T3>
T2 ParseEnumOptionString(EnumName_t<T1, T2> const *enum_names, const T3 option_string, T1 *unrecognised, void (*warn)(T3))
{
	T3 ptr = option_string, cur;
	T2 ret = static_cast<T2>(0);
	T2 tmp = T2::INVALID;

	if (unrecognised)
		*unrecognised = nullptr;

	while (*ptr) {
		// Skip over whitespace:
		for (; *ptr == L' '; ptr++) {}

		// Mark start of current entry:
		cur = ptr;

		// Scan until the next whitespace or end of string:
		for (; *ptr && *ptr != L' '; ptr++) {}

		if (*ptr) {
			// NULL terminate the current entry and advance pointer:
			*ptr = L'\0';
			ptr++;
		}

		// Lookup the value of the current entry:
		tmp = core::lookup_enum_val<T1, T2> (enum_names, cur, T2::INVALID);
		if (tmp != T2::INVALID) {
			ret |= tmp;
		} else {
			if (unrecognised && !(*unrecognised)) {
				*unrecognised = cur;
			} else {
				warn(cur);
				ret |= T2::INVALID;
			}
		}
	}
	return ret;
}

}
