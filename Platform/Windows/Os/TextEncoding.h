#pragma once

#include <windows.h>

#include <cstring>
#include <span>
#include <string>

// UTF-8 -> UTF-16 over [first, last) using the Win32 API.
// Replaces std::wstring_convert (deprecated since C++17, removed in C++26).
// Invalid sequences become U+FFFD instead of throwing.
inline std::wstring utf8_to_wstring(const char *first, const char *last)
{
	if (!first || last <= first)
		return std::wstring();

	const int len = MultiByteToWideChar(CP_UTF8, 0, first, (int)(last - first), nullptr, 0);
	if (len <= 0)
		return std::wstring();

	std::wstring ret(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, first, (int)(last - first), &ret[0], len);
	return ret;
}
inline std::wstring utf8_to_wstring(const std::string &str)
{
	return utf8_to_wstring(str.data(), str.data() + str.size());
}

// Shader buffers are not null-terminated:
// bound the search for the end of the first line by their size.
inline std::wstring utf8_first_line_to_wstring(std::span<const char> data)
{
	if (data.empty())
		return std::wstring();

	const char *newline = (const char *)memchr(data.data(), '\n', data.size());
	return utf8_to_wstring(data.data(), newline ? newline : data.data() + data.size());
}

inline std::string to_utf8(const std::wstring &wstr)
{
	if (wstr.empty())
		return std::string();
	const int len = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, nullptr, 0, nullptr, nullptr);
	if (len == 0)
		return std::string();
	std::string utf8_str(len, 0);
	WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), -1, &utf8_str[0], len, nullptr, nullptr);
	return utf8_str;
}
