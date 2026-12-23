# Loader Exports and Injector

This page is for launchers and tools that load the DLL. Mod authors do not need it.

## DLL exports

The module definition file `Platform/Windows/Root/exports.def` lists these names:

| Library | Exports |
|---------|---------|
| `d3d11.dll` | `D3D11CreateDevice`, `D3D11CreateDeviceAndSwapChain`, `D3D11On12CreateDevice` |
| `dxgi.dll` | `CreateDXGIFactory`, `CreateDXGIFactory1`, `CreateDXGIFactory2` |

The file also exports `CBTProc`, which is not in the real `d3d11.dll`.
The injector looks for `CBTProc` to check that the DLL was loaded into the process.

## Injector functions

The injector is a separate library, built from `InjectorLib/Injector.cpp`.
All functions are exported with C linkage.

| Function | Purpose |
|----------|---------|
| `HookLibrary(module_path, hook, mutex)` | Loads the DLL and installs a `WH_CBT` hook that calls `CBTProc`. |
| `UnhookLibrary(hook, mutex)` | Removes the hook and frees the DLL. |
| `WaitForInjection(module_path, target_process, timeout)` | Waits for the process to start and checks that the DLL is loaded in it. Default timeout 10. |
| `StartProcess(exe_path, work_dir, start_args)` | Starts the game executable. |
| `Inject(pid, module_path, timeout)` | Loads the DLL into a running process. Default timeout 15. |

`HookLibrary` returns these codes on failure:

| Code | Meaning |
|------|---------|
| 100 | Another loader is running. It holds the named mutex `Local\3DMigotoLoader`. |
| 200 | The DLL could not be loaded. |
| 300 | The DLL has no `CBTProc` export. |
| 400 | The hook could not be installed. |

`Inject` returns 0 on success and these codes on failure:

| Code | Meaning |
|------|---------|
| 100 | The process could not be opened. |
| 110 | The DLL path is missing or the file was not found. |
| 120 | `kernel32.dll` was not found. |
| 130 | `LoadLibraryW` was not found. |
| 200 | Memory could not be allocated in the process. |
| 300 | The DLL path could not be written to the process. |
| 400 | The remote thread could not be created. |
| 500 | The load did not finish before the timeout. |
| 510 | Waiting for the remote thread failed. |
| 600 | `LoadLibraryW` failed in the process, so the DLL is not loaded. |
| 700 | The exit code of the remote thread could not be read. |

Call `UnhookLibrary` when the hook is no longer needed.
