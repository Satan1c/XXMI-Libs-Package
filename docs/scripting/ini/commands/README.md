# Commands

A command is a `key = value` line in a command list section. The key names the command and the value holds its arguments. Commands run in the order they are written.

## Phases

A key can start with `pre ` or `post ` (case-insensitive, one space) to put the command in one list only:

```ini
pre Draw = 3, 0
post Run = CustomShaderFoo
```

Without a prefix, a command goes to its default list when it has one:

- Pre list: the draw and dispatch commands, `analyse_options`, `Dump`, `Store`, `store_async`, `clear`, `reset_per_frame_limits`, `preset`, `exclude_preset`, resource copies and binds (`Target = Source`), assignments to variables, IniParams and pools (`$x = 1`, `x0 = 1`), `local`, `Run = CustomShaderFoo`, `handling = skip`, and the `SnapshotInitialTextures`, `RestoreInitialTextures` and `special = draw_3dmigoto_overlay` values.
- Both lists: `if`, `elif`, `else` and `endif`, `CheckTextureOverride`, `Run = CommandListFoo`, `CommandListFoo = ...`, `handling = abort`, `Play` and `Stop`. "Both" means the pre and post lists when the section has a post list, and the pre list otherwise.

## Commands

| Command | Purpose | Page |
| --- | --- | --- |
| `Draw`, `DrawAuto`, `DrawIndexed`, `DrawIndexedInstanced`, `DrawInstanced`, `Dispatch` | Issue a draw or compute dispatch | [draw.md](draw.md) |
| `DrawInstancedIndirect`, `DrawIndexedInstancedIndirect`, `DispatchIndirect` | Issue a draw or dispatch with arguments read from a buffer | [draw.md](draw.md) |
| `Target = Source`, `clear` | Copy or bind a resource, clear a view | [copy.md](copy.md) |
| `Run`, `CommandListFoo = ...` | Run a custom shader or command list, copy a command list reference | [run.md](run.md) |
| `preset`, `exclude_preset`, `reset_per_frame_limits`, `CheckTextureOverride` | Apply a preset, reset per-frame limits, check a texture override | [run.md](run.md) |
| `if`, `elif`, `else`, `endif`, `local` | Conditional blocks and local variables | [flow.md](flow.md) |
| `handling` | Skip the game's draw call or stop the command lists | [handling.md](handling.md) |
| `special` | Draw the overlay | [flow.md](flow.md) |
| `Store`, `store_async`, `SnapshotInitialTextures`, `RestoreInitialTextures` | Read a GPU value into a variable, save and restore texture state | [state.md](state.md) |
| `Play`, `Stop` | Start or stop a sound | [sound.md](sound.md) |
| `analyse_options`, `Dump` | Set frame analysis options and dump resources | [debug.md](debug.md) |

Assignments such as `$x = 1` and `$x += 2` are described in [variables](../variables/README.md) and [expressions](../expressions/README.md).

Recursion, proxy command lists and execution limits are in [command lists](../command-lists/README.md).
