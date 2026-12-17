#pragma once

#include <windows.h>

#include <string>

#include "../Profiling/ScopedPhaseTimer.h"

template<typename Visitor>
bool EnumerateDirectoryEntries(const std::wstring &search_path, AccumulatedPhaseTimer &find_timer, Visitor visitor)
{
	WIN32_FIND_DATA find_data;
	HANDLE handle;
	{
		AccumulatedPhaseTimer::Slice slice(find_timer);
		handle = FindFirstFile(search_path.c_str(), &find_data);
	}
	if (handle == INVALID_HANDLE_VALUE)
		return false;

	BOOL more;
	do {
		visitor(find_data.cFileName, !!(find_data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
		AccumulatedPhaseTimer::Slice slice(find_timer);
		more = FindNextFile(handle, &find_data);
	} while (more);

	FindClose(handle);
	return true;
}
