# Frame analysis

Frame analysis writes the resources used by one frame to disk: render targets, textures, buffers and constant buffers, with a log of the draws.
It needs hunting enabled (`[Hunting] hunting = 1`).
The trigger is in [Hunting settings](settings/hunting.md). The `dump_usage` key is in [Rendering settings](settings/rendering.md).

## Start and stop

The `analyse_frame` key starts an analysis. The sample binds it to `no_modifiers VK_F8`.

- Press the key to start. The analysis covers every draw until the next `Present`, then the overlay shows `Frame analysis saved to <folder>`.
- Press the key again during an analysis to stop it. The log shows `Frame analysis aborted`.
- With `hold` in `analyse_options`, the analysis runs while the key is held and stops when it is released.
- With hunting off or soft disabled, the key does nothing.

Folder names have one-second resolution, so a second start within the same second fails.

Example:

```ini
[Hunting]
hunting = 1
analyse_frame = no_modifiers VK_F8
analyse_options = dump_rt dump_tex jps txt
```

## Options

`analyse_options` sets the options for every analysis. Put it in `[Hunting]` or in a command list. Values are separated by spaces.

### Bind selection

| Value | Dumps |
|-------|-------|
| `dump_rt` | Render targets bound to the draw. |
| `dump_depth` | The depth buffer bound to the draw. |
| `dump_tex` | Textures and buffers bound as shader resource views. |
| `dump_cb` | Constant buffers bound to the draw. |
| `dump_vb` | Vertex buffers bound to the draw. |
| `dump_ib` | The index buffer bound to the draw. |

### Formats

| Value | Output |
|-------|--------|
| `jps`, `jpg`, `jpeg` | 2D textures as JPEG (`.jpg`). |
| `dds` | 2D textures as DDS. |
| `jps_dds`, `jpg_dds`, `jpeg_dds` | 2D textures as JPEG, or as DDS when the JPEG save fails. This is the default for textures. |
| `buf` | Buffers as binary. |
| `txt` | Buffers as text. |
| `desc` | A `.dsc` description file. |

Buffers from a draw are written as text only when `dump_cb`, `dump_vb` or `dump_ib` is set and no buffer format is given.
Update, unmap and command list dumps write both binary and text buffers when no buffer format is given.

### Other options

| Value | Effect |
|-------|--------|
| `clear_rt` | Clears each render target and UAV to zero the first time the analysis binds it. |
| `persist` | Keeps these options for every draw in the analysis, not only the next one. |
| `filename_reg` | Moves the draw number to the end of the file name. See [File names](#file-names). |
| `filename_handle` | Adds `@<handle>` to the file name. |
| `hold` | Runs the analysis while the trigger key is held. |
| `dump_on_unmap` | Dumps a resource after each `Unmap`. |
| `dump_on_update` | Dumps a resource after each update call. |
| `deferred_ctx_immediate` | Reads the resource through the immediate context for dumps from deferred contexts. The code comment says this may not be thread safe. |
| `deferred_ctx_accurate` | Queues texture and buffer dumps from deferred contexts and writes them later. |
| `share_dupes` | Keeps the deduplicated files in `FrameAnalysisDeduped`, beside the DLL, so analyses share them. See [Output](#output). |
| `symlink` | Uses symbolic links instead of hard links for the deduplicated files. |
| `mono` | Accepted for compatibility. Dumps are always mono, so it changes nothing. |
| `log` | Accepted for compatibility. The log is always written. |

On a deferred context, draw and update dumps are skipped unless `deferred_ctx_immediate` or `deferred_ctx_accurate` is set. The log warns about `dump_on_unmap` and `dump_on_update` in that case.

The combined legacy values `dump_rt_jps`, `dump_rt_dds`, `dump_depth_dds`, `dump_tex_jps`, `dump_tex_dds`, `dump_cb_txt`, `dump_vb_txt` and `dump_ib_txt` still parse.
`dump_depth_jps` parses too, but the code marks it as not working yet.
[Deprecated and removed features](../scripting/ini/deprecated.md) lists the older forms.

### Per-draw options

A command list can set options with `analyse_options = <values>`. The options apply to the next draw that runs during an analysis.
They are cleared after that draw unless `persist` is included. An unknown word in a command list's `analyse_options` logs a warning. The command is still accepted.
Use this to dump one shader's draws instead of the whole frame:

```ini
[ShaderOverride_Body]
hash = 0123456789abcdef
Run = CommandListBodyDump

[CommandListBodyDump]
analyse_options = dump_tex dds
```

The hash in this example is a placeholder.

The dumps of a draw run after its `post` commands. They miss a resource that a command list binds only for the draw and unbinds in `post`.
Use the [`Dump`](../scripting/ini/commands/debug.md#dump) command in the command list to write such a resource.

## Output

Each analysis writes a folder named `FrameAnalysis-YYYY-MM-DD-HHMMSS` in the DLL directory.

- `log.txt` holds the analysis log.
- `ctx-0x<pointer>` subfolders hold dumps from deferred contexts.
- `deduped` holds one copy of each 2D texture and buffer dump, named `<hash>-<format>.<ext>`.

Each dump is saved once in `deduped`. The file in the analysis folder is a hard link to that copy, so identical resources take no extra space.
If a hard link fails, for example on a FAT32 partition, the file is saved as a Windows shortcut instead.
A deduplicated file that reaches the hard link limit of 1023 is rotated to a new copy, and the log says `Max hard links exceeded, rotating deduped file`.

With `[Rendering] dump_usage = 1`, the analysis folder also gets `ShaderUsage.txt` when the analysis ends. The file lists each shader hash with the render targets, depth targets, UAVs and registers it uses. Marking a shader or buffer also writes `ShaderUsage.txt` to the DLL folder.

## File names

Draw dumps follow this pattern. Each part is present only when its option or stage applies:

1. `ctx-0x<pointer>\` for dumps from a deferred context.
2. `<frame>.` when `hold` is set.
3. `<draw>-` with the six-digit draw call number. With `filename_reg` the number moves to the end.
4. A stage prefix such as `ps-` for a pixel shader bind.
5. The bind name: the register letter and index, such as `t0`.
6. `=<hash>` with the resource hash.
7. `@<handle>` when `filename_handle` is set.
8. One `-<stage>=<hash>` for each shader bound to the draw, using `vs`, `hs`, `ds`, `gs`, `ps` or `cs`.
9. The extension, which follows the format.

Example built from this pattern, with placeholder hashes:

```text
000123-ps-t0=0123456789abcdef-ps=fedcba9876543210.dds
```

Dumps made on update or unmap, and dumps from the command list `Dump` command, use this pattern:

```text
<draw>.<counter>-<type>=<hash>@<handle>.<ext>
```

`<draw>` is the draw call number and `<counter>` counts the non-draw dumps.
The `@<handle>` part is always present for these dumps.

## Keeping dumps small

- Turn on only the bind groups you need. `dump_tex` alone is smaller than all six groups.
- Pick one 2D format and one buffer format.
- Set `dump_mips = 0` in `[Hunting]` to stop DDS dumps from writing the full mip chain. The default is `1`.
- Use `dump_on_update` and `dump_on_unmap` only when you need every change, because each change writes a file.
- Use `hold` to limit the analysis to the frames where the key is held.
- Put options in a command list for one shader instead of the whole frame.
- Delete old `FrameAnalysis-*` folders. With `share_dupes`, identical resources are kept once across analyses.

## Complete example

1. Add the settings below to a file in `Mods` or to `d3dx.ini`, and start the game.
2. Go to the scene and press `F8`.
3. Wait for `Frame analysis saved to` in the overlay.
4. Open the newest `FrameAnalysis-*` folder and read `log.txt`.

```ini
[Hunting]
hunting = 1
analyse_frame = no_modifiers VK_F8
analyse_options = dump_rt dump_tex jps txt
```
