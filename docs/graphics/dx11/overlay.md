# Overlay

The overlay draws text on top of the game while XXMI runs.
It shows notices, which are log messages at a notice level, and in hunting mode it shows the shader and buffer lines.

## Notices

| Level | Duration | Color |
|-------|----------|-------|
| `DIRE` | 20 seconds | Red |
| `WARNING` | 10 seconds | OrangeRed |
| `NOTICE` | 5 seconds | Orange |
| `INFO` | 2 seconds | LimeGreen |

A notice stays on screen for the duration of its level.
The timer starts on the first frame that draws the notice.

A notice that is still on screen is cleared when the config reloads.

The overlay is drawn in hunting mode, while a notice is on screen, or while the performance monitor is on (the `monitor_performance` key in [hunting.md](../../common/hunting.md)).

## Settings

`verbose_overlay` is set in the `[Hunting]` section. Its default is `false`. The sample sets it to `1`.

- With `1`, shader lines show each shader's type and 64-bit hash, and vertex and index buffer lines appear.
- With `0`, the buffer lines are hidden, and so is each shader line whose shader has no info text.

`show_warnings` is set in the `[Logging]` section. Its default is `true`.

- With `show_warnings` on, warning messages appear on the overlay and the warning beep plays.
- Without it, only `INFO` messages appear on the overlay, and the warning beep does not play.
