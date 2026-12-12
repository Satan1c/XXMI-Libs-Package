#include "ShaderFixesIndex.h"

#include <string>
#include <vector>

#include <windows.h>

#include "../globals.h"
#include "../../Common/log.h"
#include "../../../Core/ShaderFixesIndex.h"

static xxmi::core::ShaderFixesIndex shader_fixes_index;

static bool scan_shader_fixes(std::vector<std::wstring> &file_names)
{
	wchar_t pattern[MAX_PATH];
	WIN32_FIND_DATA find_data;

	swprintf_s(pattern, MAX_PATH, L"%ls\\*", G->shaders.SHADER_PATH);
	HANDLE find = FindFirstFile(pattern, &find_data);
	if (find == INVALID_HANDLE_VALUE) {
		LogInfo("ShaderFixes index: unable to list %ls, error %u\n", G->shaders.SHADER_PATH, GetLastError());
		return false;
	}

	do {
		file_names.push_back(find_data.cFileName);
	} while (FindNextFile(find, &find_data));
	FindClose(find);

	return true;
}

void RebuildShaderFixesIndex()
{
	std::vector<std::wstring> file_names;

	shader_fixes_index.BeginRebuild();
	if (G->shaders.SHADER_PATH[0] && scan_shader_fixes(file_names)) {
		shader_fixes_index.Rebuild(file_names);
		LogInfo("ShaderFixes index: %Iu entries\n", shader_fixes_index.Size());
		return;
	}

	shader_fixes_index.Invalidate();
	LogInfo("ShaderFixes index unavailable, probing the file system for each shader\n");
}

bool ShaderFixesMayContain(const wchar_t *path)
{
	return shader_fixes_index.MayContain(path);
}

void ShaderFixesIndexAdd(const wchar_t *path)
{
	shader_fixes_index.Add(path);
}
