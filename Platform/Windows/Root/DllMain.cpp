#include "DllMainCommon.h"
#include "../../../Graphics/DirectX11/InitializeDLL.h"

#include "../Os/ReShadeRuntime.hpp"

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

// This callback proc allows us to hook into any application we need. It is
// installed from an external program (of matching bit size) with code like:
//
// HMODULE module = LoadLibraryA("d3d11.dll");
// HOOKPROC fn = (HOOKPROC)GetProcAddress(module, "CBTProc");
// HHOOK hook = SetWindowsHookEx(WH_CBT, fn, module, 0);
// ... launch the game ...
// UnhookWindowsHookEx(hook);
//
// If it loads us named d3d11.dll it seems we may actually be able to just work
// with no further heroics (confirmed in Unity games at least), but beware that
// we will be hooked into *every* application, including core OS components,
// which we may want to bail from in DllMain.
//
// This method can even get us into Windows Store apps, if the external program
// installing the hook has the permissions to do so (UIAccess=true, digitally
// signed by a trusted root certificate, run from Program Files), but beware
// that by itself is not enough for us to be functional inside a Windows Store
// app - we don't automatically intercept the real d3d11.dll, and any attempt
// to breach the container (say, by accessing one of our files outside of where
// the container allows) may result in us being mercilessly killed.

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