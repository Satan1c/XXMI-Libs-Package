#pragma once

#include <string>
#include <windows.h>
#include <cstring>
#include <span>
#include <cstdio>
#include <share.h>
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"

// Plain-words text for an HRESULT, ending in the symbolic name and hex code for bug reports:
// "file not found (ERROR_FILE_NOT_FOUND, 0x80070002)".
// Only for failure paths: it formats a message and allocates.
std::wstring DescribeHresult(HRESULT hr);

// This DLL's own module handle, set by the composition root in DllMain.
extern HMODULE migoto_handle;

// UTF-8 -> UTF-16 over [first, last) using the Win32 API.
// Replaces std::wstring_convert (deprecated since C++17, removed in C++26).
// Invalid sequences become U+FFFD instead of throwing.
inline std::wstring utf8_to_wstring(const char *first, const char *last)
{
	if (!first || last <= first)
		return std::wstring();

	const int len = MultiByteToWideChar(CP_UTF8, 0, first, static_cast<int>(last - first), nullptr, 0);
	if (len <= 0)
		return std::wstring();

	std::wstring ret(len, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, first, static_cast<int>(last - first), &ret[0], len);
	return ret;
}
inline std::wstring utf8_to_wstring(const std::string &str)
{
	return utf8_to_wstring(str.data(), str.data() + str.size());
}

// Shader buffers are not null-terminated:
// bound the search for the end of the first line by their size.
inline std::wstring utf8_first_line_to_wstring(const std::span<const char> data)
{
	if (data.empty())
		return std::wstring();

	const char *newline = static_cast<const char *>(memchr(data.data(), '\n', data.size()));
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

inline bool ReadIniFileBytes(const wchar_t *ini, std::string *bytes)
{
	// Text mode so CRLF line endings are translated as before.
	FILE *f = _wfsopen(ini, L"rt", _SH_DENYNO);
	if (!f)
		return false;

	char buf[4096];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), f)) > 0)
		bytes->append(buf, n);
	fclose(f);

	return true;
}

template<typename Visitor>
bool EnumerateDirectoryEntries(const std::wstring &search_path, AccumulatedPhaseTimer &find_timer, const Visitor visitor)
{
	WIN32_FIND_DATA find_data;
	HANDLE handle;
	{
		const AccumulatedPhaseTimer::Slice slice(find_timer);
		handle = FindFirstFile(search_path.c_str(), &find_data);
	}
	if (handle == INVALID_HANDLE_VALUE)
		return false;

	BOOL more;
	do {
		visitor(find_data.cFileName, !!(find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
		const AccumulatedPhaseTimer::Slice slice(find_timer);
		more = FindNextFile(handle, &find_data);
	} while (more);

	FindClose(handle);
	return true;
}
