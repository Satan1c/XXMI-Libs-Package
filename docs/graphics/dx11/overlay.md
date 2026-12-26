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

A config reload, a ShaderFixes reload and marking a shader clear every notice.

At most 10 notices are drawn at once, in the order `DIRE`, `WARNING`, `NOTICE`, `INFO`. The rest wait, and their timers start when they are first drawn.

The overlay is drawn in hunting mode, while a notice is on screen, or while the performance monitor is on (the `monitor_performance` key in [hunting.md](../../common/hunting.md)).

## Settings

`verbose_overlay` is set in the `[Hunting]` section. Its default is `false`. The sample sets it to `1`.

- With `1`, each shader line starts with the shader's type and 64-bit hash, the vertex buffer, index buffer and render target lines appear, and the lines are left-aligned.
- With `0`, the buffer and render target lines are hidden, and so is each shader line whose shader has no info text. The lines are centred.

`show_warnings` is set in the `[Logging]` section. Its default is `true`. The sample sets it to `0`.

- With `show_warnings` on, warning messages appear on the overlay and the warning beep plays.
- Without it, warnings do not appear on the overlay and the warning beep does not play. Errors, notices and `INFO` messages still appear. The beep of a failed ShaderFixes reload does not depend on this key.
