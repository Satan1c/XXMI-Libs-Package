#pragma once

#include <windows.h>

#include <string>

template<typename Visitor>
bool EnumerateDirectoryEntries(const std::wstring &search_path, Visitor visitor)
{
	WIN32_FIND_DATA find_data;
	HANDLE handle = FindFirstFile(search_path.c_str(), &find_data);
	if (handle == INVALID_HANDLE_VALUE)
		return false;

	BOOL more;
	do {
		visitor(find_data.cFileName, !!(find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
		more = FindNextFile(handle, &find_data);
	} while (more);

	FindClose(handle);
	return true;
}
