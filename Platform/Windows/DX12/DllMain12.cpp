#include "../DllMainCommon.h"

#include "../ReShadeRuntime.hpp"
#include "ReShadeRuntime12.hpp"

// Entry point called by the d3d12.dll export wrappers (and any future hook
// registration) before the first intercepted device call.
void InitializeDLL()
{
	InitializeDllCommon("D3D12");
}

// d3d12-image bootstrap: registers the system d3d12.dll module only.
// The d3d11 image's InstallGraphicsHooks() must not run here.
// Its stem-based flags would also register d3d11.dll and dxgi.dll,
// which the live d3d11.dll image already hooks (double-hook).
static const DllImageHooks d3d12_image = { RegisterD3D12Module, nullptr };

BOOL WINAPI DllMain(HMODULE hModule, DWORD fdwReason, LPVOID lpvReserved)
{
	return DllMainCommon(hModule, fdwReason, lpvReserved, d3d12_image);
}
