# Loader settings

These keys are in the `[Loader]` section. The loader workflow is described in [loading.md](../loading.md).

## Keys read by the DLL

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `loader` | executable name | none | `XXMI Launcher.exe` | Executable that may load the DLL. | Restart |
| `target` | executable name or path | none | `Game.exe` | Executable that may load the DLL. | Restart |
| `check_target_even_without_loader` | bool | `false` | commented out | Checks `target` when the DLL is loaded without the loader. | Restart |

The DLL reads these keys at startup. A reload does not apply changes to them.

### Target check

When the DLL attaches, it stays active only if one of these is true:

1. The DLL is in the same folder as the executable.
2. The executable name matches `loader`.
3. The path of the executable ends with `target`.

Otherwise, or when `d3dx.ini` cannot be read, attach fails and the DLL does not load.

Names are compared ignoring case.

With `check_target_even_without_loader = 1`, the executable path must also end with `target`, ignoring case. Without a `target`, this check passes.
A `target` that does not start with a backslash must begin at a folder boundary, so `Game.exe` matches `C:\Games\Game.exe` but not `C:\Games\MyGame.exe`.
A `target` that starts with a backslash, such as `\Bin\Game.exe`, must match the end of the path from that backslash.
The folder boundary rules apply to both checks.
If the check fails, the DLL passes D3D11 calls through to the real library and disables its core functionality.

## Keys read by the injector

The console injector reads these keys. The DLL does not read them.
See [loading.md](../loading.md) for their meaning.

| Key | Sample | Note |
|-----|--------|------|
| `module` | `d3d11.dll` | DLL to load. Required, and so is `target`. Nothing in the DLL reads it. |
| `check_version` | commented out | `true` (default) refuses a DLL whose description does not contain `3Dmigoto`. For the original 3DMigoto, it also refuses a version older than 1.3.15. `false` skips the check, for a third-party DLL that uses the same hook method. |
| `require_admin` | `true` | Relaunches the loader elevated. Default `false`. |
| `entry_point` | commented out | Exported function used as the hook procedure. Default `CBTProc`. |
| `hook_proc` | commented out | Windows hook type passed to `SetWindowsHookEx`. Accepts a `WH_*` name in any case or its number. Default `WH_CBT`. Other values give an error and exit. |
| `wait_for_target` | commented out | `true` (default) waits until 3DMigoto is seen loaded in the target. `false` skips the wait. |
| `launch` | commented out | Path of the program to start before waiting, without arguments. Default none. |
| `delay` | commented out | Seconds the loader stays open after the target is seen, or from the start when `wait_for_target` is `false`. Default `0`. `-1` never closes it. |

## Examples

### Load into one game

```ini
[Loader]
target = Game.exe
loader = XXMI Launcher.exe
```

### Check the target when the DLL is loaded from the game folder

```ini
[Loader]
target = Game.exe
check_target_even_without_loader = 1
```

## Complete example

```ini
[Loader]
target = Game.exe
loader = XXMI Launcher.exe
module = d3d11.dll
require_admin = true
```
