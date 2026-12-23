# Diagnostics

The performance monitor shows on the overlay where the CPU time of a frame goes.

## Performance monitor

The keys are listed in [Hunting settings](settings/hunting.md).

`[Hunting] monitor_performance` (sample `ctrl no_shift no_alt F9`) cycles the display through these modes. Each press clears the previous display:

| Mode | Shows |
|------|-------|
| off | Nothing. This is the first and the last step of the cycle. |
| summary | CPU time for each part of the frame and GPU cost counts per frame. |
| top command lists | The command lists that use the most CPU time, with and without their sub-lists. |
| top commands | The commands that use the most CPU time, split into pre and post commands. |
| CTO warning | The commands that stop the implicit post CheckTextureOverride from being optimised out. |

The CTO warning step is skipped unless the config uses an implicit post CheckTextureOverride and a command prevents its optimisation.

The display refreshes every `[Hunting] monitor_performance_interval` seconds. The default is `1.0`. The sample sets `2.0`.
The first line, `Performance Monitor <fps>fps`, is the frame rate over the last interval.
Each cost line shows microseconds per frame and then its fps figure.

`freeze_performance_monitor` (sample `no_ctrl shift no_alt F9`) freezes the display and writes its text to the log at the `info` level.
Press it again to unfreeze. It does nothing while the mode is off.

To refresh the display every 2 seconds, set this in `[Hunting]`. Then press `Ctrl+F9` until the mode you need appears:

```ini
[Hunting]
monitor_performance_interval = 2.0
```

The command views of the performance monitor include the commands inside `if` and `else` blocks.
