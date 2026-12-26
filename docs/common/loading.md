# Loading

XXMI starts in two stages.
`DLL_PROCESS_ATTACH` reads the settings, checks the target and installs the graphics hooks.
The first device or factory call reads the rest of the configuration and opens the log.

## Startup order

On `DLL_PROCESS_ATTACH`, the DLL does the following in order:

1. Records the DLL and game executable paths.
2. Reads `d3dx.ini` from the DLL directory. If the file cannot be read, attach fails and the DLL does not load.
3. Opens the ReShade hook log `com_log.txt` when `[Logging] log_level` is set and not `disabled`. If another process holds the file, `com_log1.txt` to `com_log10.txt` are tried.
4. Checks that the DLL is in the intended game. The check passes when the DLL and the executable share a directory, when the path of the executable ends with `[Loader] target`, or when its file name matches `[Loader] loader`. If the check fails, attach fails and the DLL does not load.
5. Installs the graphics hooks for the system `d3d11.dll` and `dxgi.dll`.

The first call to `D3D11CreateDevice*`, `CreateDXGIFactory1` or `CreateDXGIFactory2` runs the one-time setup:

1. Reads the rest of the configuration (see [configuration.md](configuration.md)). This opens `d3d11_log.txt` when logging is on (see [logging.md](logging.md)).
2. Runs a late target check when `[Loader] check_target_even_without_loader = 1`. It compares the end of the executable path with `[Loader] target`.
3. Waits `[System] dll_initialization_delay` milliseconds (default `0`).

While the DLL is not in the intended target, `D3D11CreateDeviceAndSwapChain` passes through to the system function.

## Proxy DLL

Copy the XXMI `d3d11.dll` next to the game executable. The game loads it in place of the system copy.

Only `d3d11.dll` is a proxy.
The DXGI entry points `CreateDXGIFactory`, `CreateDXGIFactory1` and `CreateDXGIFactory2` are exported from this file, so there is no `dxgi.dll` proxy.

## Loader

The console loader injects the DLL with a `WH_CBT` hook instead of copying it into the game directory.
It reads `d3dx.ini` from its working directory, not from the game folder.
It reads these `[Loader]` keys:

| Key | Default | Meaning |
|-----|---------|---------|
| `target` | required | Executable name to wait for |
| `module` | required | DLL to load, such as `d3d11.dll` |
| `check_version` | `true` | Check that the DLL is 3DMigoto or XXMI. The original 3DMigoto must be 1.3.15 or later |
| `require_admin` | `false` | Relaunch the loader elevated |
| `entry_point` | `CBTProc` | Exported hook procedure in the DLL |
| `hook_proc` | `WH_CBT` | Windows hook type, as a `WH_*` name or a number |
| `launch` | unset | Program to start before waiting |
| `wait_for_target` | `true` | Wait until 3DMigoto is seen loaded in the target |
| `delay` | `0` | Seconds the loader stays open after 3DMigoto is loaded in the target, or from the start with `wait_for_target = false`. `-1` keeps it open. |

If `d3dx.ini`, its `[Loader]` section, `target` or `module` is missing, the loader prints its usage text and waits for Enter before it exits.
Only one loader can run at a time. A second one stops with `Another instance of the 3DMigoto Loader is already running`.
Other launchers can use the [loader exports](../graphics/dx11/loader-exports.md).
`target` and `module` are required in `[Loader]`. Key details are in [Loader settings](settings/loader.md).

## Failure behavior

- A DLL that fails the target check returns `FALSE` from attach, so it does not load.
- A missing `d3dx.ini` in the DLL directory stops the DLL from loading.
