# Hunting

Hunting shows the shaders and buffers that the game binds in the current scene, and its render targets when `[Rendering] dump_usage = 1`.
You step through them with keys, and mark one to copy its hash or write its code to `ShaderFixes`.
Hunting is off by default (`hunting = 0`).

## Modes

Set `hunting` in the `[Hunting]` section:

| Value | Meaning |
|-------|---------|
| `0` | Off. Only `reload_config`, `wipe_user_config`, `monitor_performance` and `freeze_performance_monitor` are registered, so `toggle_hunting` does nothing. |
| `1` | On. |
| `2` | Soft disabled. The keys are registered and `toggle_hunting` turns hunting on. Until then the keys that select, mark or start a frame analysis do nothing. `reload_fixes`, `reload_config`, `wipe_user_config` and the performance monitor keys still work. |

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
| `next_marking_mode` | Moves `marking_mode` to the next value. Works only while hunting is on. |
| `show_original` | While held, replaced shaders run their original code, and `[ShaderOverride*]` command lists do not run. `[Present]` still runs. Works only while hunting is on. |
| `done_hunting` | Clears the selection, so skipped shaders are drawn again, and empties the lists of visited shaders and buffers. Works only while hunting is on. |
| `kill_deferred` | While held, deferred command lists are not run. Released, they run again. Works only while hunting is on. |
| `reload_fixes` | Reloads the shader fixes. See [Live reload](live-reload.md). |
| `reload_config` | Reloads the config. See [Live reload](live-reload.md). |
| `wipe_user_config` | Deletes `d3dx_user.ini` and reloads the config. See [Persistent variables](persistent-variables.md). |
| `analyse_frame` | Starts a [frame analysis](frame-analysis.md). Press it again to abort. |
| `monitor_performance` | Cycles the performance monitor mode. See [Diagnostics](diagnostics.md). |
| `freeze_performance_monitor` | Freezes or unfreezes the performance monitor display. |

The lists of visited shaders and buffers are also emptied after 60 seconds without a key press.

## Marking

`marking_mode` sets what happens to the draws of the selected shader, buffer or render target:

| Value | Effect |
|-------|--------|
| `skip` | Draws that use it are not rendered. Dispatches of a selected compute shader are not run. |
| `original` | Its replaced shader is not used, so the original code runs. Works only for shaders. |
| `pink` | Its draws are rendered in hot pink. A compute shader has no colour, so its dispatches are skipped. A draw that cannot be made pink, for example because its pixel shader uses class instances, is skipped. |
| `mono` | No effect. Nothing is highlighted. |

`next_marking_mode` cycles through them in this order: `skip`, `original`, `pink`, then back to `skip`. It leaves out `mono`, which has no effect.
`marking_mode` has no default. Set it in the file, as the sample does with `marking_mode = skip`.

`marking_actions` takes a space-separated list of these values:

| Value | Action when a shader or render target is marked |
|-------|-------------------------------------------------|
| `clipboard` | Copies the hash to the clipboard. |
| `hlsl` | Decompiles the shader and writes it to `ShaderFixes`. |
| `asm`, `assembly` | Writes the disassembly to `ShaderFixes`. With `hlsl`, it is used when decompiling fails or the decompiled code does not compile. |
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

The top line lists each shader stage that has visited shaders, as `VS:<pos>/<total>`. `VB` or `VB<slot>`, `IB` and `RT` are added once a buffer, a buffer slot or a render target is selected.
`<pos>` is the 1-based position of the selected item, or `0` when nothing is selected.

- A selected line such as `PS:` shows the first line of its file in `ShaderFixes`, when one exists.
- With `verbose_overlay = 1`, the line starts with `<type> <hash>:` and is shown even without a file. Lines for the selected vertex buffer, index buffer and render target appear only in this mode. Buffer lines also show the vertex or index count and the first vertex or index of the last draw that used the buffer.
- The bottom line shows `Shader Hunting Mode (marking: <mode>)`.

The sample sets `verbose_overlay = 1`. Its comment recommends the file route over copying hashes from the screen.

## Output

Marking writes into `ShaderFixes`, which is the `[Rendering] override_directory` folder.
Each marked shader gets one shader file: `regex` is tried first, then `hlsl`, then `asm`.
Without `override_directory`, the overlay shows a warning and no shader file or screenshot is saved. The `clipboard` action still works.

| File | Written by | Content |
|------|------------|---------|
| `<hash>-<type>.txt` | `asm`, `regex` | The disassembly, patched when `regex` wrote it. HLSL that did not compile is added in a comment block. |
| `<hash>-<type>_replace.txt` | `hlsl` | The decompiled HLSL, with the disassembly in a comment block. |
| `<hash>-<type>.jpg` | `mono_snapshot` | The back buffer screenshot. |

[Live reload](live-reload.md) loads both kinds of shader file.

`<type>` is `ps`, `vs`, `cs`, `gs`, `ds` or `hs`. Snapshots of buffers and render targets use `vb`, `ib` or `rt`, with an 8-digit hash.

If the file already exists, marking keeps it, updates its timestamp, and logs `marked shader file already exists`. Rename or delete the old file to write it again. A `.bin` cache file without its `.txt` file also stops the write. Delete the `.bin` file.

Example after marking one pixel shader with the default actions:

```text
ShaderFixes/0123456789abcdef-ps_replace.txt
```

The hash in this name is an example.
