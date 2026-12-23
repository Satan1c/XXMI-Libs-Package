# Debug a Mod

This guide shows how to find out why a mod does not work.
It covers the log, the warnings, frame analysis and live reload.

## What you will build

No new mod. You will turn on the logs, read them, dump one resource for inspection, and reload the config without restarting the game.

## What you need

- The mod you want to debug.
- A text editor for the log file.

## Steps

### 1. Turn on the log and warnings

```ini
[Logging]
log_level = debug
show_warnings = 1
```

- `log_level` sets how much goes to `d3d11_log.txt`. The levels are `disabled`, `warning`, `info` and `debug`. The sample `d3dx.ini` uses `disabled`.
- `show_warnings = 1` shows warnings on the overlay.

See [logging](../common/logging.md).

### 2. Read the log

Start the game and open `d3d11_log.txt` in the DLL folder.
Search for `Unrecognised entry` and for the name of your section.
Each section name appears when XXMI reads it. A missing name means the section was not read.

The log is overwritten on each start. Copy it before you start the game again.

### 3. Analyse one frame

Set `hunting = 1` in `[Hunting]`. Then press F8, the `analyse_frame` key in the sample `d3dx.ini`, to write a frame analysis.
The output goes to a `FrameAnalysis-` folder in the DLL folder, with a `log.txt` file.

To dump one resource from your mod, use `Dump` in a section that runs for the draw:

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
analyse_options = dump_rt dds
Dump = dds ps-t0
```

- `analyse_options` sets what the frame analysis writes for this draw. Here it writes the render targets as DDS files.
- `Dump = dds ps-t0` writes the resource in slot `ps-t0`. The target can also be a `[Resource]` section or a pool element, but not a whole pool.

Both lines act only while a frame analysis runs.
See [frame analysis](../common/frame-analysis.md) and [frame analysis commands](../scripting/ini/commands/debug.md).

### 4. Reload the config

Press `reload_config` (F10 in the sample `d3dx.ini`) to reread `d3dx.ini` and the mod files without restarting.
Shaders are reloaded with `reload_fixes`, which needs `hunting` set to a value other than 0.
See [live reload](../common/live-reload.md).

## Common mistakes

- **The log is empty.** `log_level` is `disabled`.
- **The old log is gone.** The log is overwritten on each start. Copy it first.
- **The section is missing from the log.** The file is outside the `Mods` folder, or the section name is misspelled.
- **`reload_fixes` does nothing.** `hunting` is `0`, so the key is not registered.
- **F8 does nothing.** `hunting` is `0`, so the key is not registered.
- **`Dump` is an unrecognised entry.** The target is a whole pool or an undeclared name. Name one element of the pool.

## Reference

- [Logging](../common/logging.md)
- [Frame analysis](../common/frame-analysis.md)
- [Live reload](../common/live-reload.md)
- [Hunting](../common/hunting.md)
