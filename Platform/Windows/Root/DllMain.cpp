#include "Platform/Windows/Root/DllMainCommon.h"
#include <locale>
#include <chrono>
#include <thread>
#include <delayimp.h> // Delay-load helpers
#include "Graphics/Common/util_min.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "../../../Graphics/DirectX11/Commands/D3D11Operands.h"
#include "Script/Host/IniHost.h"
#include "Platform/Windows/Os/System.h"
#include "Platform/Windows/Os/ReShadeRuntime.hpp"
#include "Script/Ini/IniConfig.h"
#include <cstdio>
#include <memory>
#include <share.h>
#include "Graphics/DirectX11/util.h"

// The Log file and the Globals are both used globally.
// These are the actual definitions of the variables.
// All other uses will be via the extern in the globals.h and log.h files.

// Globals used to be allocated on the heap, which is pointless given that it is global.
// It is also fragile now that the profile helper has a second entry point,
// which does not use the same init paths as the regular dll.
// Statically allocate it as StaticG and point the old G pointer to it,
// to avoid needing to change every reference.
Globals StaticG;
Globals* G = &StaticG;

RuntimeGlobals& GetRuntimeGlobals()
{
	return *G;
}

CoreState& core_state()
{
	return *G;
}

FILE* LogFile = 0;		// off by default.
bool gLogDebug = false;
LogVerbosity gLogVerbosity = LogVerbosity::INVALID;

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

bool matches_exe_name(
	const std::optional<std::string_view>& setting,
	const std::filesystem::path& exe_basename)
{
	if (!setting || setting->empty())
		return false;

	const auto name = std::filesystem::path(std::u8string_view(
		reinterpret_cast<const char8_t *>(setting->data()), setting->size()
	));

	// Settings must contain filenames, not paths.
	if (name.has_root_path() || name.has_parent_path())
		return false;

	return path_component_equal(exe_basename, name);
}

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

// This function checks if 3DMigoto is running in the intended executable.
// It is similar to verify_intended_target(),
// which DllMain uses to bail out of unwanted executables when using the 3DMigoto loader,
// and uses the same [Loader]target ini setting
// (because adding a second setting would be confusing).
// But in this case we could be loaded from the game directory,
// so we can't simply unload outselves,
// and still need to pass d3d11.dll exported functions through to the original.
// We just will skip wrapping/hooking the device/context or intercepting the swap chain.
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

	// If we are loading into an application with a generic name like "game.exe",
	// we may want to check part of the directory structure as well.
	// So we will do the comparison using the end of the full executable path.
	target_len = wcslen(target);
	exe_len = wcslen(exe_path);
	if (exe_len < target_len)
		return false;

	// Unless we are matching a full path,
	// we do expect the match be immediately following a directory separator,
	// even if this was not explicitly stated in the target string:
	if (target[0] != L'\\' && exe_len > target_len && exe_path[exe_len - target_len - 1] != L'\\')
		return false;

	return !_wcsicmp(exe_path + exe_len - target_len, target);
}

static void initialize_once(const char *image_name)
{
	InitializeCriticalSectionPretty(&G->locks.mCriticalSection);
	InitializeCriticalSectionPretty(&G->locks.mResourcesLock);
	InitializeCriticalSectionPretty(&resource_creation_mode_lock);
	InitializeCriticalSectionPretty(&G->locks.mShaderBindingsLock);

	const char* default_locale = setlocale(LC_CTYPE, nullptr);
	G->config.gDefaultLocale = default_locale ? default_locale : "";

	RegisterExpressionOperands();
	LoadConfigFile();

	G->config.bIntendedTargetExe = verify_intended_target_late();
	if (!G->config.bIntendedTargetExe) {
		LogInfo("Executable does not match [Loader]Target setting, disabling core functionality\n");
		return;
	}

	if (G->config.gDllInitializationDelay > 0) {
		LogInfo("Delaying DLL initialization by %dms...\n", G->config.gDllInitializationDelay);
		this_thread::sleep_for(chrono::milliseconds(G->config.gDllInitializationDelay));
	}

	LogInfo("\n***  %s DLL successfully initialized.  ***\n\n", image_name);
}

void InitializeDllCommon(const char *image_name)
{
	static std::once_flag init_flag;

	std::call_once(init_flag, initialize_once, image_name);
}

static bool attach_process(const HMODULE hModule, const DllImageHooks &image)
{
	migoto_handle = hModule;

	gDllPath = get_module_path(hModule);
	gExePath = get_module_path(nullptr);

	if (gDllPath.empty() || gExePath.empty())
		return false;

	if (!gConfig.load(gDllPath.parent_path() / "d3dx.ini"))
		return false;

	InitializeGraphicsHooks();
	if (image.after_graphics_init)
		image.after_graphics_init();

	if (!verify_intended_target())
		return false;

	if (image.after_target_check)
		image.after_target_check();

	return true;
}

BOOL DllMainCommon(const HMODULE hModule, const DWORD fdwReason, const LPVOID lpvReserved, const DllImageHooks &image)
{
	switch (fdwReason)
	{
		case DLL_PROCESS_ATTACH:
			return attach_process(hModule, image);

		case DLL_PROCESS_DETACH:
			// Process termination: Windows will reclaim process resources.
			if (lpvReserved != nullptr)
				break;
			UninstallGraphicsHooks();
			break;
	}

	return true;
}

static FARPROC WINAPI DliNotifyHook2(unsigned dliNotify, PDelayLoadInfo pdli)
{
	if (dliNotify == dliNotePreLoadLibrary && _stricmp(pdli->szDll, "D3DCompiler_47.dll") == 0)
	{
		// Prefer loading up-to-date system D3DCompiler DLL over local variants.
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

bool IniConfig::ReadFile(const std::filesystem::path& path, std::string& buffer)
{
    using File = std::unique_ptr<FILE, decltype(&std::fclose)>;

    const File file(_wfsopen(path.c_str(), L"rb", _SH_DENYWR), &std::fclose);

    if (!file)
        return false;

    // Determine file size.
    if (_fseeki64(file.get(), 0, SEEK_END) != 0)
        return false;

    const auto file_size = _ftelli64(file.get());

    if (file_size < 0 ||
        static_cast<unsigned long long>(file_size) > buffer.max_size())
        return false;

    if (_fseeki64(file.get(), 0, SEEK_SET) != 0)
        return false;

    // Read the entire file into a contiguous buffer.
    const auto size = static_cast<std::size_t>(file_size);

    buffer.resize(size);

    if (size != 0) {
        const auto bytes_read = std::fread(buffer.data(), 1, size, file.get());

        if (bytes_read != size || std::ferror(file.get())) {
            buffer.clear();
            return false;
        }
    }

    return true;
}

static bool InitializeHooksLog()
{
    const auto log_directory = g_reshade_dll_path.parent_path();
    auto log_path = log_directory / L"com_log.txt";

    std::error_code ec;

    if (reshade::log::open_log_file(log_path, ec))
        return true;

    auto last_error = ec;

    for (int i = 1; i <= 10; ++i)
    {
        std::error_code exists_ec;

        if (!std::filesystem::exists(log_path, exists_ec) || exists_ec)
            break;

        log_path = log_directory / (L"com_log" + std::to_wstring(i) + L".txt");

        if (reshade::log::open_log_file(log_path, ec))
            return true;

        last_error = ec;
    }

    return false;
}

void InitializeGraphicsHooks()
{
    g_module_handle = migoto_handle;

    g_reshade_dll_path = gDllPath;
    g_target_executable_path = gExePath;

    const auto log_level = gConfig.get("Logging", "log_level");

    if (!log_level || iequals(*log_level, "disabled"))
        return;

    if (!InitializeHooksLog())
        return;

    reshade::log::message(reshade::log::level::info,
        "Initializing XXMI DLL loading...\n"
        "  XXMI DLL Path: '%s'\n"
        "  Target Exe Path: '%s'",
        g_reshade_dll_path.u8string().c_str(),
        g_target_executable_path.u8string().c_str()
    );
}

void UninstallGraphicsHooks()
{
    reshade::hooks::uninstall();
    reshade::log::message(reshade::log::level::info, "Graphics hooks uninstallation complete");
}

// Apply all queued hooks.
bool InstallQueuedHooks()
{
    if (!reshade::hook::apply_queued_actions())
    {
        LogInfo("Failed to apply queued hooks\n");
        return false;
    }

    return true;
}

void InstallGraphicsHooks()
{
    reshade::log::message(reshade::log::level::info, "Installing graphics hooks...");

    const std::filesystem::path module_name = g_reshade_dll_path.stem();

    const bool is_d3d = _wcsnicmp(module_name.c_str(), L"d3d", 3) == 0;
    const bool is_dxgi = _wcsicmp(module_name.c_str(), L"dxgi") == 0;
    const bool is_opengl = _wcsicmp(module_name.c_str(), L"opengl32") == 0;
    const bool is_dinput = _wcsnicmp(module_name.c_str(), L"dinput", 6) == 0;
    const bool is_asi = g_reshade_dll_path.extension() == L".asi";

    // UWP apps do not have write access to the application directory, so never default the base path to it for them
    const bool default_base_to_target_executable_path = !is_d3d && !is_dxgi && !is_opengl && !is_dinput && !is_asi && !is_uwp_app();

    g_reshade_base_path = get_base_path(default_base_to_target_executable_path);

    std::filesystem::path export_module_path;
    const auto get_target_path = [](bool any, const wchar_t* dll) { return any ? dll : get_system_path() / dll; };

    reshade::hooks::register_module(get_target_path(!export_module_path.empty() && is_dxgi, L"d3d11.dll"));
    //reshade::hooks::register_module(get_target_path(!export_module_path.empty() && is_dxgi, L"d3d12.dll"));
    reshade::hooks::register_module(get_target_path(!export_module_path.empty() && is_d3d && !is_dxgi, L"dxgi.dll"));

    reshade::log::message(reshade::log::level::info, "Graphics hooks installation complete");
}

void InitializeDLL()
{
	InitializeDllCommon("D3D11");
}

// The d3d11 image installs the graphics hooks only after the target check.
static const DllImageHooks d3d11_image = { nullptr, InstallGraphicsHooks };

BOOL WINAPI DllMain(HMODULE hModule, DWORD fdwReason, LPVOID lpvReserved)
{
	return DllMainCommon(hModule, fdwReason, lpvReserved, d3d11_image);
}

// This callback proc allows us to hook into any application we need.
// It is installed from an external program (of matching bit size) with code like:
//
// HMODULE module = LoadLibraryA("d3d11.dll");
// HOOKPROC fn = (HOOKPROC)GetProcAddress(module, "CBTProc");
// HHOOK hook = SetWindowsHookEx(WH_CBT, fn, module, 0);
// ... launch the game ...
// UnhookWindowsHookEx(hook);
//
// If it loads us named d3d11.dll it seems we may actually be able to just work with no further heroics
// (confirmed in Unity games at least),
// but beware that we will be hooked into *every* application, including core OS components,
// which we may want to bail from in DllMain.
//
// This method can even get us into Windows Store apps,
// if the external program installing the hook has the permissions to do so (UIAccess=true,
// digitally signed by a trusted root certificate, run from Program Files),
// but beware that by itself is not enough for us to be functional inside a Windows Store app - we don't automatically intercept the real d3d11.dll,
// and any attempt to breach the container (say,
// by accessing one of our files outside of where the container allows) may result in us being mercilessly killed.

// Keep track of whether this process has pinned the DLL.
// 0 = Not checked
// 1 = Successfully pinned
// -1 = Not the target process
static volatile LONG g_module_pin_state = 0;

static void PinDllForTargetProcess()
{
    // Already processed in this process?
    if (InterlockedCompareExchange(&g_module_pin_state, 0, 0) != 0)
        return;

    const auto exe_basename = gExePath.filename();

    // Only pin the DLL in the intended game process.
    if (!matches_exe_name(gConfig.get("Loader", "target"), exe_basename))
    {
        InterlockedCompareExchange(&g_module_pin_state, -1, 0);
        return;
    }

    // Ensure only one thread performs the pin operation.
    if (InterlockedCompareExchange(&g_module_pin_state, 1, 0) != 0)
        return;

    HMODULE pinned_module = nullptr;

    if (!GetModuleHandleExW(
        GET_MODULE_HANDLE_EX_FLAG_PIN |
        GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
        reinterpret_cast<LPCWSTR>(&PinDllForTargetProcess),
        &pinned_module))
    {
        InterlockedExchange(&g_module_pin_state, 0);
    }
}

LRESULT CALLBACK CBTProc(_In_ int nCode, _In_ WPARAM wParam, _In_ LPARAM lParam)
{
	PinDllForTargetProcess();
	return CallNextHookEx(0, nCode, wParam, lParam);
}
