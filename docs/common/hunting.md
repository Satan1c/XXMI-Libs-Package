# Hunting

Hunting mode lets you inspect the shaders and resources that the game binds.
Hunting is off by default (`hunting = 0`).

## Modes

Set `hunting` in the `[Hunting]` section:

| Value | Meaning |
|-------|---------|
| `0` | Off. Read as soft disabled, so the hunting keys below are not registered except `reload_config`, `wipe_user_config`, `monitor_performance` and `freeze_performance_monitor`. |
| `1` | On. |
| `2` | Soft disabled. |

Frame analysis needs `hunting = 1` (see [frame-analysis.md](../graphics/dx11/frame-analysis.md)).

## Keys

The `[Hunting]` section binds these keys. The defaults below come from the sample `d3dx.ini`.

| Key | Default | Action |
|-----|---------|--------|
| `toggle_hunting` | `no_modifiers NO_VK_DECIMAL VK_NUMPAD0` | Switch hunting between enabled and soft disabled |
| `show_original` | `no_modifiers VK_F9` | Show the original resource |
| `reload_fixes` | `no_modifiers VK_F10` | Reload shader fixes |
| `reload_config` | `no_modifiers VK_F10` | Reload `d3dx.ini` |
| `wipe_user_config` | `ctrl alt no_shift VK_F10` | Delete the saved persistent variables |

The `previous_*`, `next_*` and `mark_*` keys step through and mark pixel, vertex, compute, geometry, domain and hull shaders, render targets, index buffers, vertex buffers and vertex buffer slots.

`reload_config`, `wipe_user_config`, `monitor_performance` and `freeze_performance_monitor` work even when hunting is off.

## Marking

`marking_mode` takes `skip`, `mono`, `original` or `pink`. `mono` has no effect: nothing is highlighted. The sample sets `skip`.
The code has no default for `marking_mode`, so the mode is unset when the key is absent.
Cycling through the modes goes `skip`, `original`, `pink`, `mono`, then back to `skip`.

`marking_actions` takes a space-separated list of these values:

| Value | Meaning |
|-------|---------|
| `hlsl` | Select HLSL shader dumps |
| `asm`, `assembly` | Select assembly shader dumps |
| `regex`, `ShaderRegex` | Select shader regex dumps |
| `clipboard` | Copy the shader hash text to the clipboard |

When the key is absent, `marking_actions` is `hlsl asm`. The sample sets `clipboard hlsl asm regex`.
Other values are not documented on this page.

## Output

Shader dumps selected by `hlsl`, `asm` or `regex` are text files named `<hash>-<type>.txt` in the shader folder.
`<hash>` is the 64-bit shader hash as 16 hex digits.
Frame analysis output goes to a `FrameAnalysis-<date>-<time>` folder (see [frame-analysis.md](../graphics/dx11/frame-analysis.md)).
