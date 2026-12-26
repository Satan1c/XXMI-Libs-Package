# Logging settings

These keys are in the `[Logging]` section. The log levels are described in [logging.md](../logging.md).

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `log_level` | `disabled`, `warning`, `info`, `debug` | `disabled` | `disabled` | Level written to `d3d11_log.txt`. An unknown value gives a warning and counts as missing. Any value except `disabled` also opens `com_log.txt` in the DLL folder at startup; that part needs a restart. | Yes |
| `show_warnings` | bool | `true` | `0` | Shows warnings on the overlay and plays the warning beep. `0` hides warnings only; errors and notices still show. | Yes |
| `unbuffered` | bool | `false` | `0` | Writes the log without buffering. Takes effect when the log file opens. | Restart |
| `debug_locks` | bool | `false` | `0` | Enables lock dependency checks. | Enables only |
| `force_cpu_affinity` | bool | `false` | `0` | Sets the process CPU affinity to CPU 0. | Stays set once applied |
| `crash` | integer | `0` | `0` | `0` is off. Any other value installs the crash handler, which writes a `3DM-YYYYMMDDHHMMSS.dmp` minidump to the working directory of the game. `2` opens an interactive handler. | Changes the level. Cannot turn off |
| `waitfordebugger` | integer | `0` | commented out | Waits for a debugger to attach when above `0`. `1` or more waits. Above `1` breaks into the debugger. | Waits again |

`calls`, `debug`, `force_cpu_affinity`, `waitfordebugger`, `crash`, `debug_locks` and `show_warnings` work only in `d3dx.ini`. In an included file they give a warning.

## Examples

### Log info without buffering

```ini
[Logging]
log_level = info
unbuffered = 1
```

### Interactive crash handler

With `crash = 2`, the handler waits instead of continuing. It beeps every 5 seconds until one of these keys is pressed: Ctrl+Alt+Q quits, Ctrl+Alt+K kills the process, Ctrl+Alt+C continues and Ctrl+Alt+B breaks into the debugger.

```ini
[Logging]
crash = 2
```

## No effect or deprecated

The older keys `calls` and `debug` are read only when `log_level` is absent or not recognised.
See [deprecated.md](../../scripting/ini/deprecated.md).

## Complete example

```ini
[Logging]
; Write info messages and warnings to the log file.
log_level = info
show_warnings = 1

; Write the log without buffering.
unbuffered = 1

; Keep the crash handler off.
crash = 0
```
