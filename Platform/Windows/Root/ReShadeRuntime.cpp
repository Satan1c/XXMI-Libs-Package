#include "../Os/ReShadeRuntime.hpp"

#include "../../../Graphics/DirectX11/util.h"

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
