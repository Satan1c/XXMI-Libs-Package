#include "ReShadeRuntime12.hpp"

#include "../ReShadeRuntime.hpp"
#include "../../../Graphics/DirectX11/util.h"

// The d3d12.dll image registers ONLY the system d3d12.dll module. It must
// never register d3d11.dll or dxgi.dll: those are already intercepted by the
// live d3d11.dll image, and a second registration would double-hook them.
// This replaces the d3d11 image's InstallGraphicsHooks(),
// whose stem-based flags would register d3d11.dll and dxgi.dll.
void RegisterD3D12Module()
{
    reshade::hooks::register_module(get_system_path() / L"d3d12.dll");

    reshade::log::message(reshade::log::level::info,
        "d3d12 image: registered module system32\\d3d12.dll");
}
