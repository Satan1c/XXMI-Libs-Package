# Hunting settings

These keys are in the `[Hunting]` section. The hunting workflow is described in [hunting.md](../hunting.md).
A reload applies the keys on this page only when `hunting` is `1` or `2`. With `0`, the DLL reads only `hunting`, `overlay_buffer_hash_lifetime`, `reload_config`, `wipe_user_config` and the performance monitor keys.

## Keys

| Key | Values | Default | Sample | Effect |
|-----|--------|---------|--------|--------|
| `hunting` | `0`, `1`, `2` | `0` | `0` | `1` turns hunting on. `2` registers the hunting keys, with hunting off until `toggle_hunting` turns it on. `0` turns hunting off and registers no hunting keys, including `toggle_hunting`. |
| `toggle_hunting` | key binding | none | `no_modifiers NO_VK_DECIMAL VK_NUMPAD0` | Turns hunting on or off. Registered only when `hunting` is not `0`. |
| `repeat_rate` | integer | `8` | `6` | Auto-repeat rate for the next and previous keys, from `0` (off) to `1000`. A negative value uses `1`; above `1000` uses `1000`. Both log a warning. |
| `monitor_performance_interval` | float, seconds | `1.0` | `2.0` | How often the performance monitor updates. |
| `verbose_overlay` | bool | `false` | `1` | Shows more hunting details on the overlay. |
| `dump_mips` | bool | `true` | not in sample | Includes the mip chain in `.dds` dumps. `0` writes only the top mip and the first array slice. |
| `marking_mode` | `skip`, `original`, `pink` | none | `skip` | How draws that use the selected shader, buffer or render target are highlighted. `skip` does not draw them, `original` draws them with the unpatched shader, `pink` draws them in pink and skips compute shaders. `mono` has no effect. Unset highlights nothing. |
| `next_marking_mode` | key binding | none | `no_modifiers VK_DECIMAL VK_NUMPAD0` | Cycles through the marking modes `skip`, `original` and `pink`. Works only while hunting is on. |
| `marking_actions` | space-separated list | `clipboard hlsl` | `clipboard hlsl asm regex` | Actions taken when a shader, buffer or render target is marked. `mono_snapshot` saves the back buffer as a `.jpg` in `override_directory`; `snapshot_if_pink` limits it to `marking_mode = pink`. All values are listed in [hunting.md](../hunting.md#marking). |
| `analyse_options` | frame analysis option names | none | commented out | Options for frame analysis. See [frame-analysis.md](../frame-analysis.md). |
| `overlay_buffer_hash_lifetime` | integer, frames | `-1` | `-1` | How many frames a buffer hash can go unseen before hunting drops it from the visited vertex and index buffer sets. Any negative value turns this tracking off, except when `track_region_hashes` is on, where it is read as `0`. |
| `take_screenshot` | key binding | none | `no_modifiers VK_SNAPSHOT` | Nothing in this repo reads this key. |

### Key bindings

These keys bind a key to an action. The sample file sets them all except `kill_deferred`. A key that is not set is not bound.
The syntax is described in [key-bindings.md](../key-bindings.md).

| Key | Action |
|-----|--------|
| `done_hunting` | Clears the selection, so skipped shaders are drawn again, and empties the lists of visited shaders and buffers. Works only while hunting is on. |
| `reload_fixes` | Reloads the ShaderFixes files that changed since the last load, and puts back the original shader where no file is left. Without a config reload, it also removes ShaderRegex patches. See [live-reload.md](../live-reload.md). |
| `reload_config` | Reloads `d3dx.ini`. |
| `wipe_user_config` | Deletes the user config file and reloads settings. |
| `show_original` | Holds the fixes off while the key is held, to compare with the original output. Works only while hunting is on. |
| `monitor_performance` | Steps through the performance monitor pages: summary, top command lists, top commands, `CheckTextureOverride` warnings (only when there are any), off. |
| `freeze_performance_monitor` | Freezes the performance monitor display and writes its text to `d3d11_log.txt` (needs `log_level` `info` or `debug`). Does nothing while the monitor is off. |
| `analyse_frame` | Analyses the next frame into a `FrameAnalysis-<date>-<time>` folder in the install directory. A second press stops it, and with the `hold` option it runs while the key is held. Works only while hunting is on. The frame analysis commands of INI files do nothing unless this key is bound. |
| `kill_deferred` | While held, deferred command lists are not run. Released, they run again. Works only while hunting is on. |

`reload_config`, `wipe_user_config`, `monitor_performance` and `freeze_performance_monitor` are registered even when `hunting` is `0`.

### Selection keys

Each shader or buffer type has three keys: `previous_`, `next_` and `mark_` followed by the name.

| Name | Selects |
|------|---------|
| `pixelshader` | Pixel shaders |
| `vertexshader` | Vertex shaders |
| `computeshader` | Compute shaders |
| `geometryshader` | Geometry shaders |
| `domainshader` | Domain shaders |
| `hullshader` | Hull shaders |
| `indexbuffer` | Index buffers |
| `vertexbuffer` | Vertex buffers |
| `vertexbuffer_slot` | Vertex buffer slots, with `previous_` and `next_` only |
| `rendertarget` | Render targets, with `previous_`, `next_` and `mark_` |

The sample file binds the render target keys, but they are commented out.
The render target keys work without `dump_usage`; only writing the ShaderUsage file needs it.

## Marking mode on reload

A reload applies `marking_mode` only when its value differs from the value of the previous load.
Removing the key counts as a change and clears the mode.
A reload with `hunting = 0` also clears it, so the next reload with hunting on applies the value in the file.
Use `next_marking_mode` to change the mode during a session.

## Examples

### Turn hunting on with a toggle

```ini
[Hunting]
hunting = 2
toggle_hunting = no_modifiers VK_F12
```

With `hunting = 2`, hunting starts off and the toggle key turns it on.

### Dump HLSL and copy hashes to the clipboard

```ini
[Hunting]
hunting = 1
marking_actions = clipboard hlsl
```

## No effect or deprecated

- `marking_mode = mono` has no effect.
- `take_screenshot` is not read by this repo.
- `mark_snapshot` is replaced by the `mono_snapshot` value of `marking_actions`.
- Other removed keys are listed in [deprecated.md](../../scripting/ini/deprecated.md).

## Complete example

```ini
[Hunting]
hunting = 1
marking_mode = skip
next_marking_mode = no_modifiers VK_DECIMAL VK_NUMPAD0
marking_actions = clipboard hlsl asm regex
verbose_overlay = 0
repeat_rate = 6
monitor_performance_interval = 2.0

previous_pixelshader = no_modifiers VK_DECIMAL VK_NUMPAD1
next_pixelshader = no_modifiers VK_DECIMAL VK_NUMPAD2
mark_pixelshader = no_modifiers VK_DECIMAL VK_NUMPAD3

toggle_hunting = no_modifiers NO_VK_DECIMAL VK_NUMPAD0
reload_config = no_modifiers VK_F10
```
