# Diagnostics

The DLL writes timing and performance information that shows where a config reload or a frame spends its time.
There are no new keys.

## Reload timings

At `log_level = info` or `debug`, loading the config logs how long each phase took:

```
Reload phase <name>: <ms> ms
Reload phase <name>: <ms> ms (<count> <unit>)
Reload phase log writes: <ms> ms (<count> writes)
```

The loading phases are logged at startup and on each reload; a phase that does not run is not logged:

| Phase | Covers |
|-------|--------|
| `ini file read (d3dx.ini)` | reading `d3dx.ini` |
| `ini file read (includes and user config)` | reading included files and the user config |
| `ShaderFixes index` | listing the replacement shader directory |
| `globals and Constants` | global settings and `[Constants]` |
| `Resource sections` | `[Resource]` and pool sections |
| `command list sections` | custom shader and command list sections |
| `ShaderOverride` | `[ShaderOverride]` sections |
| `ShaderRegex` | `[ShaderRegex]` sections |
| `TextureOverride` | `[TextureOverride]` sections |
| `present and clear command lists` | the present and clear sections |
| `optimiser` | the command list optimiser |

A reload also logs:

| Phase | Covers |
|-------|--------|
| `lock wait` | waiting for the lock before the reload |
| `free and clear` | releasing the previous config |
| `MarkAll`, `[Constants] run` | the steps after the config is loaded |
| `log writes` | time the reloading thread spent writing the log |
| `regex cache flush` | writing the [shader regex cache](../graphics/dx11/shader-regex-cache.md) |
| `total` | the whole reload, including the cache flush |

The `total` value can be larger than the one in `Reloaded config in <s>s`, which leaves out the cache flush.
The `optimiser` line replaces `Command List Optimiser finished after <ms>ms`.

Some work is summed over many items and logged with a count.
Its time is also part of the phases above.
These are the names:

- `include find calls`, `include exclude matching`, `directory walk`
- `Resource file lookup`, `Resource parse excluding file lookup`
- `TextureOverride hash and fuzzy key check`, `TextureOverride common getters`, `TextureOverride command list`, `TextureOverride registration`, `TextureOverride sort and register lists`
- `command list parse`, `command list parser chain`

## Performance monitor

The performance monitor is opened with the `[Hunting] monitor_performance` key.
Its summary has a section for the time spent in `Map` and `Unmap`:

```
Map/Unmap paths (CPU, included in Map/Unmap overhead):
<path>: <time>us/frame ~<fps>fps (<count> calls/frame)
```

The paths are:

- `Map: early out`, `Map: hash tracking`, `Map: deny CPU read`, `Map: region hashes`, `Map: divert copy`
- `Unmap: early out`, `Unmap: data cache`, `Unmap: rehash`, `Unmap: copy back`, `Unmap: texture state`

The command views of the performance monitor include the commands inside `if` and `else` blocks.

## Other log lines

`error: disassembly of shader came back empty` is logged at `info` when a shader dump gets no disassembly text.
