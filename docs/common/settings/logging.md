# Logging settings

These keys are in the `[Logging]` section. The log levels are described in [logging.md](../logging.md).

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `log_level` | `disabled`, `warning`, `info`, `debug` | `disabled` | `disabled` | Level written to the log file. Unknown values use `disabled`. | Yes |
| `show_warnings` | bool | `true` | `0` | Shows warnings on the overlay and plays the warning beep. | Yes |
| `unbuffered` | bool | `false` | `0` | Writes the log without buffering. Takes effect when the log file opens. | Restart |
| `debug_locks` | bool | `false` | `0` | Enables lock dependency checks. | Enables only |
| `force_cpu_affinity` | bool | `false` | `0` | Sets the process CPU affinity to CPU 0. | Stays set once applied |
| `crash` | integer | `0` | `0` | `0` is off. Any other value installs the crash handler. `2` opens an interactive handler. | Changes the level. Cannot turn off |
| `waitfordebugger` | integer | `0` | not in sample | Waits for a debugger to attach when above `0`. `1` or more waits. Above `1` breaks into the debugger. | Waits again |

## Examples

### Log info without buffering

```ini
[Logging]
log_level = info
unbuffered = 1
```

### Interactive crash handler

With `crash = 2`, the handler waits for a key combination instead of continuing.
Each key combination uses Ctrl+Alt.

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
