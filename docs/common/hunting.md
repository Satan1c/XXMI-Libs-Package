# Hunting

Hunting shows the shaders, render targets and buffers that the game binds in the current scene.
You step through them with keys, and mark one to copy its hash or write its code to `ShaderFixes`.
Hunting is off by default (`hunting = 0`).

## Modes

Set `hunting` in the `[Hunting]` section:

| Value | Meaning |
|-------|---------|
| `0` | Off. Only `reload_config`, `wipe_user_config`, `monitor_performance` and `freeze_performance_monitor` are registered, so `toggle_hunting` does nothing. |
| `1` | On. |
| `2` | Soft disabled. The keys are registered and `toggle_hunting` turns hunting on. Until then the keys do nothing. |

[Frame analysis](frame-analysis.md) works only while hunting is on.

## Keys

The `[Hunting]` section binds these keys. Key syntax is described in [Key bindings](key-bindings.md).
[Hunting settings](settings/hunting.md) lists every key with its default.

Each shader type and buffer type has up to three selection keys, `next_<name>`, `previous_<name>` and `mark_<name>`:

| Name | Keys |
|------|------|
| `pixelshader`, `vertexshader`, `computeshader`, `geometryshader`, `domainshader`, `hullshader` | `next_`, `previous_`, `mark_` |
| `indexbuffer`, `vertexbuffer` | `next_`, `previous_`, `mark_` |
| `vertexbuffer_slot` | `next_`, `previous_` only |
| `rendertarget` | `next_`, `previous_`, `mark_`. The sample comments these out. |

Other keys:

| Key | Action |
|-----|--------|
| `toggle_hunting` | Switches between on and soft disabled. Works only when `hunting` is `1` or `2`. |
| `next_marking_mode` | Moves `marking_mode` to the next value. |
| `show_original` | While held, replaced shaders run their original code. |
| `done_hunting` | Clears the selection, so skipped shaders are drawn again, and empties the lists of visited shaders and buffers. |
| `kill_deferred` | While held, deferred command lists are not run. Released, they run again. |
| `reload_fixes` | Reloads the shader fixes. See [Live reload](live-reload.md). |
| `reload_config` | Reloads the config. See [Live reload](live-reload.md). |
| `wipe_user_config` | Deletes `d3dx_user.ini` and reloads the config. See [Persistent variables](persistent-variables.md). |
| `analyse_frame` | Starts a [frame analysis](frame-analysis.md). Press it again to abort. |
| `monitor_performance` | Cycles the performance monitor mode. See [Diagnostics](diagnostics.md). |
| `freeze_performance_monitor` | Freezes or unfreezes the performance monitor display. |

## Marking

`marking_mode` sets what the selected shader or render target does:

| Value | Effect |
|-------|--------|
| `skip` | Draws that use it are not rendered. |
| `original` | Its replaced shader is not used, so the original code runs. |
| `pink` | Its draws are rendered in hot pink. |
| `mono` | No effect. Nothing is highlighted. |

`next_marking_mode` cycles through them in this order: `skip`, `original`, `pink`, `mono`, then back to `skip`.
The code has no default for `marking_mode`. Set it in the file, as the sample does with `marking_mode = skip`.

`marking_actions` takes a space-separated list of these values:

| Value | Action when a shader or render target is marked |
|-------|-------------------------------------------------|
| `clipboard` | Copies the hash to the clipboard. |
| `hlsl` | Decompiles the shader and writes it to `ShaderFixes`. |
| `asm`, `assembly` | Writes the disassembly to `ShaderFixes`. With `hlsl`, it is used when decompiling fails. |
| `regex`, `ShaderRegex` | Writes the ShaderRegex-patched shader when one applies. Otherwise `hlsl` and `asm` run as usual. |
| `mono_snapshot` | Saves a screenshot of the back buffer as a `.jpg` in `ShaderFixes`. |
| `snapshot_if_pink` | Limits `mono_snapshot` to when `marking_mode` is `pink`. |

When the key is absent, `marking_actions` is `clipboard hlsl`. The sample sets `clipboard hlsl asm regex`.

## Walk-through: from an object on screen to its hash

This uses the sample keys. The sample sets `marking_mode = skip`, so the selected shader's draws disappear while it is selected.

1. Set `hunting = 1` in `d3dx.ini` and start the game.
2. Press `next_pixelshader` (`NUMPAD2`). The overlay shows the selected pixel shader as `PS:<pos>/<total>`.
3. Look at the object. If it disappears, the selected shader draws it.
4. If it does not, press `next_pixelshader` or `previous_pixelshader` (`NUMPAD2` or `NUMPAD1`) until it does.
5. Press `mark_pixelshader` (`NUMPAD3`). The overlay confirms the copy with `hash ... copied to clipboard` when `clipboard` is set.
6. Paste the clipboard into a text editor. The hash is 16 hex digits.
7. Check `ShaderFixes` for the new file, whose name starts with the same hash.

To find the object without skipping it, press `next_marking_mode` until the overlay shows `marking: pink`. The selected shader's draws then turn pink.

For a vertex or index buffer, use `next_vertexbuffer` and `mark_vertexbuffer` (or the `indexbuffer` keys) the same way. Marking a buffer copies its hash when `clipboard` is set. It writes no shader file. With `mono_snapshot`, it saves a `.jpg` screenshot.

## Overlay

The top line lists the number of visited shaders and buffers for each stage, such as `VS:<pos>/<total>`, `VB` or `VB<slot>`, `IB` and `RT`.
`<pos>` is the 1-based position of the selected item.

- A selected line such as `PS:` shows the first line of its file in `ShaderFixes`, when one exists and `verbose_overlay` is off.
- With `verbose_overlay = 1`, it shows `<type> <hash>:` instead. Vertex and index buffer lines appear only in this mode.
- The bottom line shows `Shader Hunting Mode (marking: <mode>)`.

The sample sets `verbose_overlay = 1`. Its comment recommends the file route over copying hashes from the screen.

## Output

Marking writes into `ShaderFixes`, which is the `[Rendering] override_directory` folder.
Each marked shader gets one shader file: `regex` is tried first, then `hlsl`, then `asm`.

| File | Written by | Content |
|------|------------|---------|
| `<hash>-<type>.txt` | `asm`, `regex` | The disassembly, patched when `regex` wrote it. HLSL that did not compile is added in a comment block. |
| `<hash>-<type>_replace.txt` | `hlsl` | The decompiled HLSL, with the disassembly in a comment block. Reloaded by [Live reload](live-reload.md). |
| `<hash>-<type>.jpg` | `mono_snapshot` | The back buffer screenshot. |

`<type>` is `ps`, `vs`, `cs`, `gs`, `ds` or `hs`. A render target snapshot uses `rt`.

If the file already exists, marking keeps it and logs `marked shader file already exists`. Rename or delete the old file to write it again.

Example after marking one pixel shader with the default actions:

```text
ShaderFixes/0123456789abcdef-ps_replace.txt
```

The hash in this name is an example.
