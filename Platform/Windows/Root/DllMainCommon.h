#pragma once

#include <Windows.h>

#include <filesystem>
#include <optional>
#include <string_view>

#include "../../../Script/Ini/IniConfig.h"

extern HMODULE migoto_handle;
extern std::filesystem::path gDllPath;
extern std::filesystem::path gExePath;
extern IniConfig gConfig;

// What differs between the d3d11 and d3d12 images.
// Everything else in DllMain is shared, and both callbacks are optional.
struct DllImageHooks {
	// Runs after InitializeGraphicsHooks() and before the target check.
	void (*after_graphics_init)();
	// Runs only when the target check passed.
	void (*after_target_check)();
};

bool matches_exe_name(
	const std::optional<std::string_view>& setting,
	const std::filesystem::path& exe_basename);

void InitializeDllCommon(const char *image_name);
BOOL DllMainCommon(HMODULE hModule, DWORD fdwReason, LPVOID lpvReserved, const DllImageHooks &image);
