# Hunting settings

These keys are in the `[Hunting]` section. The hunting workflow is described in [hunting.md](../hunting.md).
Every key on this page is read on each load, so a reload applies it.

## Keys

| Key | Values | Default | Sample | Effect |
|-----|--------|---------|--------|--------|
| `hunting` | `0`, `1`, `2` | `0` | `0` | `1` turns hunting on. `2` registers the hunting keys, with hunting off until `toggle_hunting` turns it on. `0` turns hunting off and registers no hunting keys, including `toggle_hunting`. |
| `toggle_hunting` | key binding | none | `no_modifiers NO_VK_DECIMAL VK_NUMPAD0` | Turns hunting on or off. Registered only when `hunting` is not `0`. |
| `repeat_rate` | integer | `8` | `6` | Auto-repeat rate for the next and previous keys. |
| `monitor_performance_interval` | float, seconds | `1.0` | `2.0` | How often the performance monitor updates. |
| `verbose_overlay` | bool | `false` | `1` | Shows more hunting details on the overlay. |
| `dump_mips` | bool | `true` | not in sample | Includes the mip chain when a Texture2D is dumped. |
| `marking_mode` | `skip`, `original`, `pink` | none | `skip` | Highlight mode for the selected shader or render target. `mono` has no effect. |
| `next_marking_mode` | key binding | none | `no_modifiers VK_DECIMAL VK_NUMPAD0` | Cycles through the marking modes. |
| `marking_actions` | space-separated list | `clipboard hlsl` | `clipboard hlsl asm regex` | Actions taken when a shader or buffer is marked. Values are listed in [hunting.md](../hunting.md#marking). |
| `analyse_options` | frame analysis option names | none | not in sample | Options for frame analysis. See [frame-analysis.md](../../graphics/dx11/frame-analysis.md). |
| `overlay_buffer_hash_lifetime` | integer, frames | `-1` | `-1` | How many frames a buffer hash can go unseen before hunting drops it from the visited vertex and index buffer sets. `-1` turns this tracking off. When `track_region_hashes` is on, a negative value is read as `0`. |
| `take_screenshot` | key binding | none | `no_modifiers VK_SNAPSHOT` | Nothing in this repo reads this key. |

### Key bindings

These keys bind a key to an action. The sample file sets them all except `kill_deferred`. A key that is not set is not bound.
The syntax is described in [key-bindings.md](../key-bindings.md).

| Key | Action |
|-----|--------|
| `done_hunting` | Clears the selection, so skipped shaders are drawn again, and empties the lists of visited shaders and buffers. Works only while hunting is on. |
| `reload_fixes` | Reloads the fixes in the ShaderFixes folder. |
| `reload_config` | Reloads `d3dx.ini`. |
| `wipe_user_config` | Deletes the user config file and reloads settings. |
| `show_original` | Holds the fixes off while the key is held, to compare with the original output. |
| `monitor_performance` | Shows the CPU cost of each active command list. |
| `freeze_performance_monitor` | Freezes the performance monitor display. |
| `analyse_frame` | Starts a frame analysis. |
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

## Marking mode on reload

A reload applies `marking_mode` only when its value differs from the value of the previous load.
An absent key counts as a change and clears the mode.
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
