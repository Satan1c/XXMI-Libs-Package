# Diagnostics

The DLL writes timing and performance information that shows where a config reload or a frame spends its time.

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
| `ShaderFixes index` | listing the replacement shader directory; also part of `globals and Constants` |
| `globals and Constants` | global settings and `[Constants]` |
| `Resource sections` | `[Resource]`, pool and `[Sound]` sections |
| `command list sections` | custom shader and command list sections, the `[Constants]` commands, keys and presets |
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

The keys are listed in [Hunting settings](settings/hunting.md).

`[Hunting] monitor_performance` (sample `ctrl no_shift no_alt F9`) cycles the display through these modes. Each press clears the previous display:

| Mode | Shows |
|------|-------|
| off | Nothing. This is the first and the last step of the cycle. |
| summary | CPU time for each part of the frame (such as Present, overlay, draw calls, command lists, Map/Unmap, `track_texture_updates`, `track_region_hashes`, `dump_usage` and ShaderRegex), the `Map Lookups (CPU)` hit counts, the `Resources [re]created` count for the interval, GPU cost counts per frame, and the Map and Unmap paths. |
| top command lists | The command lists that use the most CPU time, with and without their sub-lists. |
| top commands | The commands that use the most CPU time, split into pre and post commands. |
| CTO warning | The commands that stop the implicit post CheckTextureOverride from being optimised out. |

The CTO warning step is skipped unless the config uses an implicit post CheckTextureOverride and a command prevents its optimisation.

The display refreshes every `[Hunting] monitor_performance_interval` seconds. The default is `1.0`. The sample sets `2.0`.
The first line, `Performance Monitor <fps>fps`, is the frame rate over the last interval.
Each cost line shows microseconds per frame and then `~<fps>fps`, the part of 60 fps that the cost uses.

`freeze_performance_monitor` (sample `no_ctrl shift no_alt F9`) freezes the display and writes its text to the log at the `info` level.
Press it again to unfreeze. It does nothing while the mode is off.

To refresh the display every 2 seconds, set this in `[Hunting]`. Then press `Ctrl+F9` until the mode you need appears:

```ini
[Hunting]
monitor_performance_interval = 2.0
```

The summary mode includes a section for the time spent in `Map` and `Unmap`:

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
