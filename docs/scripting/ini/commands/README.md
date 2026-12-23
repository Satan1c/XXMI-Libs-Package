# Commands

A command is a `key = value` line in a command list section. The key names the command and the value holds its arguments. Commands run in the order they are written.

## Phases

A key can start with `pre ` or `post ` (case-insensitive, one space) to put the command in one list only:

```ini
pre draw = 3, 0
post run = CustomShaderFoo
```

Without a prefix, a command goes to its default list when it has one:

- Pre list: the draw and dispatch commands, `analyse_options`, `dump`, `store`, `clear`, `reset_per_frame_limits`, `preset`, `exclude_preset`, resource copies and binds (`Target = Source`), assignments to variables, IniParams and pools (`$x = 1`, `x0 = 1`), `local`, `run = CustomShaderFoo`, `handling = skip`, and the `SnapshotInitialTextures`, `RestoreInitialTextures` and `special = draw_3dmigoto_overlay` values.
- Both lists: `if`, `elif`, `else` and `endif`, `checktextureoverride`, `run = CommandListFoo`, `CommandListFoo = ...`, `handling = abort`, `play` and `stop`. "Both" means the pre and post lists when the section has a post list, and the pre list otherwise.

## Commands

| Command | Purpose | Page |
| --- | --- | --- |
| `draw`, `drawauto`, `drawindexed`, `drawindexedinstanced`, `drawinstanced`, `dispatch` | Issue a draw or compute dispatch | [draw.md](draw.md) |
| `drawinstancedindirect`, `drawindexedinstancedindirect`, `dispatchindirect` | Issue a draw or dispatch with arguments read from a buffer | [draw.md](draw.md) |
| `Target = Source`, `clear` | Copy or bind a resource, clear a view | [copy.md](copy.md) |
| `run`, `CommandListFoo = ...` | Run a custom shader or command list, copy a command list reference | [run.md](run.md) |
| `preset`, `exclude_preset`, `reset_per_frame_limits`, `checktextureoverride` | Apply a preset, reset per-frame limits, check a texture override | [run.md](run.md) |
| `if`, `elif`, `else`, `endif`, `local` | Conditional blocks and local variables | [flow.md](flow.md) |
| `handling`, `special` | Skip or abort a draw call, draw the overlay | [flow.md](flow.md) |
| `store`, `SnapshotInitialTextures`, `RestoreInitialTextures` | Read a GPU value into a variable, save and restore texture state | [state.md](state.md) |
| `play`, `stop` | Start or stop a sound | [sound.md](sound.md) |
| `analyse_options`, `dump` | Set frame analysis options and dump resources | [debug.md](debug.md) |

Assignments such as `$x = 1` and `$x += 2` are described in [variables](../variables/README.md) and [expressions](../expressions/README.md).

Recursion, proxy command lists and execution limits are in [command lists](../command-lists/README.md).
