#include "ShaderFixesIndex.h"

#include <cwctype>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_set>

#include <windows.h>

#include "globals.h"
#include "log.h"

typedef std::unordered_set<std::wstring> FileNameSet;

// Shader creation can happen on any thread and reloads on another:
// the set is only touched under this lock.
static std::mutex index_lock;
static bool index_valid = false;
static FileNameSet index_names;

static std::wstring index_key(const wchar_t *path)
{
	std::wstring_view view(path);
	size_t leaf = view.find_last_of(L"\\/");
	std::wstring key(leaf == std::wstring_view::npos ? view : view.substr(leaf + 1));

	for (wchar_t &c : key)
		c = std::towlower(c);

	return key;
}

static bool scan_shader_fixes(FileNameSet &names)
{
	wchar_t pattern[MAX_PATH];
	WIN32_FIND_DATA find_data;

	swprintf_s(pattern, MAX_PATH, L"%ls\\*", G->SHADER_PATH);
	HANDLE find = FindFirstFile(pattern, &find_data);
	if (find == INVALID_HANDLE_VALUE) {
		LogInfo("ShaderFixes index: unable to list %ls, error %u\n", G->SHADER_PATH, GetLastError());
		return false;
	}

	do {
		names.insert(index_key(find_data.cFileName));
	} while (FindNextFile(find, &find_data));
	FindClose(find);

	return true;
}

void RebuildShaderFixesIndex()
{
	FileNameSet names;
	bool valid = false;

	if (G->SHADER_PATH[0])
		valid = scan_shader_fixes(names);

	if (valid)
		LogInfo("ShaderFixes index: %Iu entries\n", names.size());
	else
		LogInfo("ShaderFixes index unavailable, probing the file system for each shader\n");

	std::lock_guard<std::mutex> lock(index_lock);
	index_valid = valid;
	index_names = std::move(names);
}

bool ShaderFixesMayContain(const wchar_t *path)
{
	std::wstring key = index_key(path);

	std::lock_guard<std::mutex> lock(index_lock);
	return !index_valid || index_names.count(key);
}

void ShaderFixesIndexAdd(const wchar_t *path)
{
	std::wstring key = index_key(path);

	std::lock_guard<std::mutex> lock(index_lock);
	if (index_valid)
		index_names.insert(std::move(key));
}
