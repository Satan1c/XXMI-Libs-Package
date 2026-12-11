#pragma once

// Registers the system d3d12.dll module with ReShade's hook manager. This is
// the d3d12 image's whole hook surface; the d3d11 image keeps d3d11.dll and
// dxgi.dll. Called once from DllMain12.cpp on DLL_PROCESS_ATTACH.
void RegisterD3D12Module();
