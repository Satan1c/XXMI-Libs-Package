# Logging

XXMI writes its log to `d3d11_log.txt` in the directory that holds the DLL.
The file opens on the first device or factory call, and only when `log_level` names a level other than `disabled`, or when `log_level` is absent or not recognised and `calls = 1` is set.
If the file cannot be opened, logging is disabled.
Each run overwrites the file.

The first lines are a banner:

- `D3D11 DLL starting init` with the DLL version and the start time, in the C `asctime` format.
- `Game path` and `3DMigoto path`.
- The `d3dx.ini` settings, starting with `[Logging]`.

## Levels

| Name | Value |
|------|-------|
| `disabled` | 0 |
| `warning` | 1 |
| `info` | 2 |
| `debug` | 3 |

## Settings

Set these keys in the `[Logging]` section of `d3dx.ini`:

| Key | Default | Meaning |
|-----|---------|---------|
| `log_level` | `disabled` | Level to write, from the table above |
| `show_warnings` | `true` | Show warnings on the overlay and play the warning beep |
| `unbuffered` | `false` | Write without buffering |
| `debug_locks` | `false` | Enable lock dependency checks |
| `force_cpu_affinity` | `false` | Set the process CPU affinity |
| `crash` | `0` | Install a crash handler |

The defaults are the values used when a key is absent.
The sample `d3dx.ini` sets `log_level` to `disabled` and `show_warnings` to `0`.
[Deprecated and removed features](../scripting/ini/deprecated.md) lists old and removed `[Logging]` keys.

To write the info level without buffering:

```ini
[Logging]
log_level = info
unbuffered = 1
```

- `calls` and `debug` are the older keys, read only when `log_level` is absent or not recognised. `calls = 1` then opens the log at the `info` level. With `debug = 1` as well, the level is `debug`.
- The DLL flushes the log on every `Present` call.
