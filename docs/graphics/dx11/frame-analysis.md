# Frame analysis

Frame analysis dumps the resources used by one frame to disk.
It needs hunting enabled (`[Hunting] hunting = 1`).

## Trigger

The sample binds the trigger in `[Hunting]`:

```ini
[Hunting]
analyse_frame = no_modifiers VK_F8
```

Press the key again during an analysis to abort it.
When hunting is not enabled, the key does nothing.

## Options

Set `analyse_options` in a `[CommandList*]` section or in the `[Hunting]` section.
Values are space-separated.

### Bind selection

| Value | Meaning |
|-------|---------|
| `dump_rt` | Render targets |
| `dump_depth` | Depth buffers |
| `dump_tex` | Shader resource views |
| `dump_cb` | Constant buffers |
| `dump_vb` | Vertex buffers |
| `dump_ib` | Index buffers |

### Formats

| Value | Meaning |
|-------|---------|
| `jps`, `jpg`, `jpeg` | Save 2D textures as JPS |
| `dds` | Save 2D textures as DDS |
| `jps_dds`, `jpg_dds`, `jpeg_dds` | Automatic 2D format. Used when no 2D format option is given. |
| `buf` | Save buffers as binary |
| `txt` | Save buffers as text |
| `desc` | Save a description file |

### Other options

| Value | Meaning |
|-------|---------|
| `hold` | Analysis runs while the trigger key is held and stops when it is released |
| `persist` | Keep these options for all later frames |
| `filename_reg` | Move the draw call number to the end of the file name |
| `filename_handle` | Add `@<handle>` after the hash in the file name |
| `log` | Deprecated. The log is always written. |
| `mono` | Deprecated. Dumps are always mono. |

These options are accepted, but their effects are not documented on this page yet:
`clear_rt`, `dump_on_unmap`, `dump_on_update`, `deferred_ctx_immediate`, `deferred_ctx_accurate`, `symlink`.

Legacy combined values are also accepted: `dump_rt_jps`, `dump_rt_dds`, `dump_depth_jps`, `dump_depth_dds`, `dump_tex_jps`, `dump_tex_dds`, `dump_cb_txt`, `dump_vb_txt` and `dump_ib_txt`.
The code marks `dump_depth_jps` as not working yet.
[Deprecated and removed features](../../scripting/ini/deprecated.md#old-forms-that-still-work) lists the newer forms.

- `analyse_options` in a command list accepts unknown words with a warning. The command is still accepted.

### Combining options

- Options from command lists are one-shot. They combine until the next draw call consumes them.
- `persist` keeps the options for all later frames.

### Defaults

- With no 2D format option, textures use the automatic 2D format.
- Draw dumps write buffers as text only when `dump_cb`, `dump_vb` or `dump_ib` is set. Otherwise they write no buffers.
- Command list, `dump_on_update` and `dump_on_unmap` dumps write both text and binary buffer files.

## Output

- Each analysis writes to a folder named `FrameAnalysis-YYYY-MM-DD-HHMMSS` in the DLL directory.
- If that folder already exists, the start is refused. At most one analysis starts per second.
- The folder holds `log.txt` with the analysis log.
- The folder is not created when hunting is off.
- Dumps from deferred contexts go into `ctx-0x<pointer>` subfolders.
- Deduplicated files go to `deduped`. With `share_dupes`, they go to `FrameAnalysisDeduped` beside the DLL instead.

## File names

Draw dumps use this pattern:

```text
<draw>-<register><index>=<hash>.<ext>
```

- `<draw>` is the six-digit draw call number.
- `<register><index>` is the bind point of the resource.
- `<hash>` is the resource hash.
- `<ext>` follows the output format.

Dumps made on resource update or unmap use this pattern:

```text
<draw>.<counter>-<type>=<hash>.<ext>
```

`<counter>` is the non-draw counter.

Deduplicated files use this pattern:

```text
<hash>-<format>.<ext>
```

`<hash>` is eight hex digits.
