#include <Windows.h>

#include <locale>
#include <chrono>
#include <thread>
#include <delayimp.h> // Delay-load helpers

#include "../../../Graphics/Common/util_min.h"
#include "../../../Graphics/Common/log.h"
#include "../../../Script/Ini/IniConfig.h"
#include "../../../Graphics/DirectX11/globals.h"
#include "../../../Graphics/DirectX11/IniHandler.h"
#include "../../../Script/Host/IniHost.h"
#include "../ReShadeRuntime.hpp"
#include "ReShadeRuntime12.hpp"

// The Log file and the Globals are both used globally, and these are the actual
// definitions of the variables.  All other uses will be via the extern in the
// globals.h and log.h files.

// Statically allocated like the d3d11 image's StaticG; every portable TU
// reaches the globals through the G pointer.
Globals StaticG;
Globals* G = &StaticG;

FILE* LogFile = 0;		// off by default.
bool gLogDebug = false;
LogVerbosity gLogVerbosity = LogVerbosity::INVALID;

// This critical section must be held to avoid race conditions when creating
// any resource. The nvapi functions used to set the resource creation mode
// affect global state, so if multiple threads are creating resources
// simultaneously it is possible for a StereoMode override or stereo/mono copy
// on one thread to affect another. This should be taken before setting the
// surface creation mode and released only after it has been restored. If the
// creation mode is not being set it should still be taken around the actual
// CreateXXX call.
CRITICAL_SECTION resource_creation_mode_lock;

HMODULE migoto_handle = nullptr;

std::filesystem::path gDllPath;
std::filesystem::path gExePath;

IniConfig gConfig;

static bool path_component_equal(const std::filesystem::path& a, const std::filesystem::path& b)
{
	return CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE) == CSTR_EQUAL;
}

static bool path_equal(const std::filesystem::path& a, const std::filesystem::path& b)
{
	const auto lhs = a.lexically_normal();
	const auto rhs = b.lexically_normal();

	auto i = lhs.begin();
	auto j = rhs.begin();

	for (; i != lhs.end() && j != rhs.end(); ++i, ++j) {
		if (!path_component_equal(*i, *j))
			return false;
	}

	return i == lhs.end() && j == rhs.end();
}

static bool matches_exe_name(
	const std::optional<std::string_view>& setting,
	const std::filesystem::path& exe_basename)
{
	if (!setting || setting->empty())
		return false;

	const auto name = std::filesystem::u8path(
		setting->begin(), setting->end()
	);

	// Settings must contain filenames, not paths.
	if (name.has_root_path() || name.has_parent_path())
		return false;

	return path_component_equal(exe_basename, name);
}

// Same policy as the d3d11 image's verify_intended_target(): the DLL may run
// in the game directory, under the configured loader, or in the configured
// target process. Nothing else.
static bool verify_intended_target()
{
	// Allow DLL loading into an executable in the same directory.
	if (path_equal(gDllPath.parent_path(), gExePath.parent_path()))
		return true;

	const auto exe_basename = gExePath.filename();

	// Allow DLL loading when started by the configured loader.
	if (matches_exe_name(gConfig.get("Loader", "loader"), exe_basename))
		return true;

	// Allow DLL loading into the configured target process.
	if (matches_exe_name(gConfig.get("Loader", "target"), exe_basename))
		return true;

	return false;
}

// Late variant used by the device entry points, mirroring the d3d11 image:
// the DLL still proxies the exports, but wrapping is skipped when the host
// executable does not match [Loader]Target.
static bool verify_intended_target_late()
{
	wchar_t exe_path[MAX_PATH];
	wchar_t target[MAX_PATH];
	size_t target_len, exe_len;

	if (!GetIniBool(L"Loader", L"check_target_even_without_loader", false, nullptr))
		return true;

	if (GetIniString(L"Loader", L"Target", nullptr, target, MAX_PATH) == 0)
		return true;

	if (!GetModuleFileName(nullptr, exe_path, MAX_PATH))
		return false;

	// If we are loading into an application with a generic name like
	// "game.exe" we may want to check part of the directory structure as well,
	// so we will do the comparison using the end of the full executable path.
	target_len = wcslen(target);
	exe_len = wcslen(exe_path);
	if (exe_len < target_len)
		return false;

	// Unless we are matching a full path we do expect the match be immediately
	// following a directory separator, even if this was not explicitly stated
	// in the target string:
	if (target[0] != L'\\' && exe_len > target_len && exe_path[exe_len - target_len - 1] != L'\\')
		return false;

	return !_wcsicmp(exe_path + exe_len - target_len, target);
}

// Entry point called by the d3d12.dll export wrappers (and any future hook
// registration) before the first intercepted device call.
void InitializeDLL()
{
	static std::once_flag init_flag;

	std::call_once(init_flag, []()
	{
		InitializeCriticalSectionPretty(&G->locks.mCriticalSection);
		InitializeCriticalSectionPretty(&G->locks.mResourcesLock);
		InitializeCriticalSectionPretty(&resource_creation_mode_lock);
		InitializeCriticalSectionPretty(&G->locks.mShaderBindingsLock);

		const char* default_locale = setlocale(LC_CTYPE, nullptr);
		G->config.gDefaultLocale = default_locale ? default_locale : "";

		LoadConfigFile();

		G->config.bIntendedTargetExe = verify_intended_target_late();
		if (!G->config.bIntendedTargetExe) {
			LogInfo("Executable does not match [Loader]Target setting, disabling core functionality\n");
			return false;
		}

		if (G->config.gDllInitializationDelay > 0) {
			LogInfo("Delaying DLL initialization by %dms...\n", G->config.gDllInitializationDelay);
			this_thread::sleep_for(chrono::milliseconds(G->config.gDllInitializationDelay));
		}

		LogInfo("\n***  D3D12 DLL successfully initialized.  ***\n\n");
	});
}

BOOL WINAPI DllMain(HMODULE hModule, DWORD fdwReason, LPVOID lpvReserved)
{
	switch (fdwReason)
	{
		case DLL_PROCESS_ATTACH:
			migoto_handle = hModule;

			gDllPath = get_module_path(hModule);
			gExePath = get_module_path(nullptr);

			if (gDllPath.empty() || gExePath.empty())
				return false;

			if (!gConfig.load(gDllPath.parent_path() / "d3dx.ini"))
				return false;

			// d3d12-image bootstrap: sets up the ReShade log paths, then
			// registers the system d3d12.dll module only. The d3d11 image's
			// InstallGraphicsHooks() must not run here - its stem-based
			// flags would also register d3d11.dll and dxgi.dll, which are
			// already hooked by the live d3d11.dll image (double-hook).
			InitializeGraphicsHooks();
			RegisterD3D12Module();

			if (!verify_intended_target())
				return false;

			break;

		case DLL_PROCESS_DETACH:
			// Process termination: Windows will reclaim process resources.
			if (lpvReserved != nullptr)
				break;
			UninstallGraphicsHooks();
			break;

		case DLL_THREAD_ATTACH:
			// Do thread-specific initialization.
			break;

		case DLL_THREAD_DETACH:
			// Do thread-specific cleanup.
			break;
	}

	return true;
}

static FARPROC WINAPI DliNotifyHook2(unsigned dliNotify, PDelayLoadInfo pdli)
{
	if (dliNotify == dliNotePreLoadLibrary && _stricmp(pdli->szDll, "D3DCompiler_47.dll") == 0)
	{
		// Prefer loading up-to-date system D3DCompiler DLL over local variants
		// Do not check system path when running in Wine though, since the D3DCompiler DLL there does not support various features
		if (GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") == nullptr)
		{
			const HMODULE d3dcompiler_47_module = LoadLibraryW((get_system_path() / L"D3DCompiler_47.dll").c_str());
			return reinterpret_cast<FARPROC>(d3dcompiler_47_module);
		}

		if (const HMODULE d3dcompiler_47_module = LoadLibraryW(L"D3DCompiler_47.dll"))
		{
			return reinterpret_cast<FARPROC>(d3dcompiler_47_module);
		}

		// Fall back to older D3DCompiler version
		if (const HMODULE d3dcompiler_43_module = LoadLibraryW(L"D3DCompiler_43.dll"))
		{
			return reinterpret_cast<FARPROC>(d3dcompiler_43_module);
		}
	}

	return nullptr;
}

// See https://learn.microsoft.com/cpp/build/reference/understanding-the-helper-function
extern "C" const PfnDliHook __pfnDliNotifyHook2 = DliNotifyHook2;
