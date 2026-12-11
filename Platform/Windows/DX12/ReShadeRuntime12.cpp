#include "ReShadeRuntime12.hpp"

#include "../ReShadeRuntime.hpp"
#include "../../../Graphics/DirectX11/util.h"
#include "../../../Script/Ini/IniConfig.h"

extern HMODULE migoto_handle;

extern std::filesystem::path gDllPath;
extern std::filesystem::path gExePath;

extern IniConfig gConfig;

bool InitializeHooksLog()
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

// The d3d12.dll image registers ONLY the system d3d12.dll module. It must
// never register d3d11.dll or dxgi.dll: those are already intercepted by the
// live d3d11.dll image, and a second registration would double-hook them.
// This replaces the d3d11 image's InstallGraphicsHooks() (ReShadeRuntime.cpp:67-92),
// whose stem-based flags would register d3d11.dll and dxgi.dll.
void RegisterD3D12Module()
{
    reshade::hooks::register_module(get_system_path() / L"d3d12.dll");

    reshade::log::message(reshade::log::level::info,
        "d3d12 image: registered module system32\\d3d12.dll");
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
