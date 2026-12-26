# Loader Exports and Injector

This page is for launchers and tools that load the DLL. Mod authors do not need it.

## DLL exports

The module definition file `Platform/Windows/Root/exports.def` lists these names:

| System DLL that exports them | Exports |
|---------|---------|
| `d3d11.dll` | `D3D11CreateDevice`, `D3D11CreateDeviceAndSwapChain`, `D3D11On12CreateDevice` |
| `dxgi.dll` | `CreateDXGIFactory`, `CreateDXGIFactory1`, `CreateDXGIFactory2` |

The built `d3d11.dll` exports all of these names.

The file also exports `CBTProc`, which is not in the real `d3d11.dll`.
`HookLibrary` and the 3DMigoto Loader install `CBTProc` as a `WH_CBT` hook, which makes Windows load the DLL into processes. In the game process, `CBTProc` pins the DLL, so it stays loaded after the hook is removed.

## Injector functions

The injector is a separate library, `3dmloader.dll`, built from `InjectorLib/Injector.cpp`. The standalone `3DMigoto Loader.exe` is described in [loading](../../common/loading.md#loader).
All functions are exported with C linkage.

| Function | Purpose |
|----------|---------|
| `HookLibrary(module_path, hook, mutex)` | Loads the DLL and installs a `WH_CBT` hook that calls `CBTProc`. |
| `UnhookLibrary(hook, mutex)` | Removes the hook and frees the DLL. |
| `WaitForInjection(module_path, target_process, timeout)` | Waits for the process to start and checks that the DLL is loaded in it. |
| `StartProcess(exe_path, work_dir, start_args)` | Starts the game executable. |
| `Inject(pid, module_path, timeout)` | Loads the DLL into a running process. |

The timeout is in seconds. `InjectorLib/Injector.h` declares the functions, with default timeouts of 10 for `WaitForInjection` and 15 for `Inject`. A caller that gets the functions with `GetProcAddress` must always pass it.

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

Every function returns 0 on success. `WaitForInjection` and `UnhookLibrary` return 1 on failure. `StartProcess` returns the `ShellExecute` error code, 32 or lower. `HookLibrary` opens the mutex first, so close `*mutex` after any failure. `UnhookLibrary` closes it after a successful hook.

`module_path` must be a full path. `target_process` is a file name without a folder. `hook` and `mutex` are pointers that `HookLibrary` fills.

Call `UnhookLibrary` when the hook is no longer needed.
