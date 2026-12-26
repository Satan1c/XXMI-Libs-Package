# Performance Tips

This page says how often your INI lines run, what they cost, and how to find an expensive one.

## Find the Expensive Part First

The shipped [`d3dx.ini`](../../Dependencies/d3dx.ini) sets these keys in `[Hunting]`:

| Key | Shipped value | Action |
| --- | --- | --- |
| `monitor_performance` | `Ctrl+F9` | Switch to the next monitor view, and off after the last one. |
| `freeze_performance_monitor` | `Shift+F9` | Stop or resume updates. Stopping also writes the text to the log. |
| `monitor_performance_interval` | `2.0` | Seconds between updates. The default without this line is `1.0`. |

The keys work with `hunting = 0`.
The log is `d3d11_log.txt`, and the frozen text reaches it only with `log_level = info` or `debug` in `[Logging]`.
The overlay cuts the text off at the bottom of the screen; the log has all of it.

All times are CPU time.
The monitor does not measure GPU time, so a line that only queues heavy GPU work looks cheap.
`~fps cost` is the time as a share of the measured interval, on a 60 fps scale: a value of 6 is a tenth of the interval.

| View | What it shows |
| --- | --- |
| CPU Performance Summary | Time per frame by part of XXMI: command lists, draw call overhead, `Present`, Map/Unmap, tracking features, `[ShaderRegex]`. Counts of hash lookups, resource copies, resources created and injected draw calls. |
| Top Command Lists | One row per section and phase (`pre` or `post`), sorted by time including the lists it runs. |
| Top Commands | One row per INI line, with separate `pre` and `post` columns, sorted by their sum. Lines inside `if` blocks are listed too. |
| post `[TextureOverride]` commands | The lines that make [`CheckTextureOverride` run a second time](#post-commands-in-textureoverride). Appears only when there are such lines. |

In the two "Top" views, `count` is runs per frame, rounded up, and `CPU/frame` is the total of those runs.
A `Run =`, `if` or `CheckTextureOverride` row includes the time of the lines it runs.
A large time with a large count means the line runs too often.
A large time with a count of 1 means one run is expensive.

### From a Slow Game to the Line

1. Open the summary. If `Command lists total`, the lookup counts and `[ShaderRegex]` overhead are all small, suspect GPU work: check `Full resource copies`, `Resources [re]created` and `Injected draw/dispatch calls` under `GPU Performance Impacting Stats`.
2. If the time is in Map/Unmap or in a tracking row, check the [settings](#settings).
3. Open Top Command Lists. Find the section with a large "Excluding sub-lists" time.
4. Open Top Commands and find the line. If it is a `Run =`, `if` or `CheckTextureOverride` row, look for the costly line inside it.
5. Look up the operation in [What Each Operation Costs](#what-each-operation-costs).

A GPU readback shows up as CPU time of the line that does it, because the line waits for the GPU.
[Diagnostics](../common/diagnostics.md) covers the Map/Unmap rows and reload timings.

## How Often Your Lines Run

| Where the line is | When it runs | What multiplies it |
| --- | --- | --- |
| `[Constants]` | When the config loads or reloads. | Nothing. |
| `[Present]` | Once per presented frame. `post` lines run after the present. | Frame rate. |
| `[Key*]` | Bindings are checked once per frame; values apply on a key event. | The check grows with the number of bindings. |
| `[ShaderOverride*]` | Around each draw, or dispatch for a compute shader, that has the shader bound. `post` lines run after it. | Draws using the shader. One draw runs the section of every bound stage that has one. |
| `[ShaderRegex*]` commands | Like `[ShaderOverride*]`, for every shader the pattern matched. | Matched shaders and their draws. |
| `[TextureOverride*]` | Only when a `CheckTextureOverride` line finds it. | Runs of that line, matching sections, and slots in a range such as `ps-t[0:7]`. |
| `[CustomShader*]`, `[CommandList*]` | Each time a `Run =` line reaches it. | Callers. `max_executions_per_frame` limits a custom shader. |
| `[Clear*]` | On each matching clear call by the game. | Clear calls per frame. |

Before adding work to a `[ShaderOverride*]`, check the `count` of that section in the monitor.

## What Each Operation Costs

| Operation | Work done | Cheaper when |
| --- | --- | --- |
| Variables, arithmetic, `if` | CPU only. | Always cheap. |
| `->Size`, `->Stride`, `->Format` | On a slot, asks Direct3D 11 about the bound resource. | Read from a custom resource, see [Performance](../scripting/ini/resources/resource-metadata.md#performance). |
| `CheckTextureOverride` | Takes a lock, finds the sections for the bound resource and runs them. | The matches for a resource are remembered until its hash changes or the config reloads. |
| Sections with `match_*` options and no `hash` | Each new resource is tested against every one of them, one by one. | Match by `hash`. The result is remembered per resource. |
| `if ps-t0 == 1` (filter index) | The same lookup as `CheckTextureOverride`. | The result can be reused within one run of a command list. |
| `->Match(...)` with hashes and description filters | Compares on the CPU. | Put hashes first, see [order](#match-operand-order). |
| `->Match(...)` with `match_dhash` | The first time for a texture, a compute shader hashes it and the CPU waits for the result. See [Computation and performance](../scripting/ini/filters/texture-filtering-advanced.md#computation-and-performance). | The hash is kept until the game writes the texture through `Map`, `UpdateSubresource`, `GenerateMips`, `ResolveSubresource` or a copy. |
| Filter pool `Pool->Match(x)` | See [Cost](../scripting/ini/pools/filter-pools.md#cost). | Entries have `match_hash`. |
| `ref` | Binds the same resource. No data is copied. | The view is reused between runs, unless `no_view_cache` is set. |
| `copy` | The GPU copies the data on every run. The destination is created when it first meets a source of a new description. | `ref` is enough, or `max_copies_per_frame` limits it. |
| `Run = CustomShader*` | Saves the pipeline state, binds yours, runs the section and restores the state, except the textures and buffers of the graphics stages, on every run. | It runs fewer times. |
| `Store` | Reads RAM if a [cached copy](../graphics/dx11/resource-data-cache.md#store) is held. Otherwise a GPU readback: the CPU waits for the GPU. | The type is in `cache_resource_data` and the game writes the buffer in a [captured way](../graphics/dx11/resource-data-cache.md#copy-updates). A `copy` custom resource is always read from the GPU. |
| `->HashRegion()` | With a copy held, hashes a region once until the data changes. Without one, reads the whole buffer back once and keeps it. After a `D3D11_MAP_WRITE` or `NO_OVERWRITE` write, reads back again after each such write. | The buffer is written in a way the [cache captures](../graphics/dx11/resource-data-cache.md#copy-updates). |
| `->SpatialHash()` | With a copy held, reads three floats on each call. Without one, reads back like `->HashRegion()`, but after a `D3D11_MAP_WRITE` or `NO_OVERWRITE` write it reads back once per frame for the same offsets and cell size. | Same as above. |

A GPU write, `UpdateSubresource` and [other writes](../graphics/dx11/resource-data-cache.md#copy-updates) drop the copy.
Until a captured write, or a hash that reads the whole buffer back and keeps it, every `Store` then reads back.
A hash of a `copy` custom resource whose source had no copy reads back every time.
Hashing a buffer type that is not cached does no readback and returns `-1`.
[Resource Data Cache](../graphics/dx11/resource-data-cache.md#readers) lists every case.

## Patterns

A `; Faster` block that leaves a section out keeps it unchanged.
A `; Slow:` comment shows the line that the next one replaces.
A `[TextureOverride*]` section runs only when a `CheckTextureOverride` line finds it, and the first pattern shows one.

### A Store on Every Draw

```ini
; Slow
[Constants]
global $distance = 0

[ShaderOverrideCharacter]
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
hash = 12345678
Store = $distance, vs-cb1, 4
```

If every matching draw of a frame holds the same value, read it once:

```ini
; Faster
[Constants]
global $distance = 0
global $read_frame = -1

[TextureOverrideCharacter]
hash = 12345678
if $read_frame != FRAME_NUMBER
    $read_frame = FRAME_NUMBER
    Store = $distance, vs-cb1, 4
endif
```

Later draws in the frame keep the value read by the first one.
If the game fills the buffer with a `Map` that the cache captures, `cache_resource_data = constant_buffer` in `d3dx.ini` also removes the wait.
[GPU Readback](../scripting/ini/examples/gpu-readback.md#reading-on-a-change) has more ways to read rarely.

### A copy Where ref Is Enough

```ini
[ResourceDiffuse]

[ShaderOverrideBody]
hash = 0123456789abcdef
; Slow: ResourceDiffuse = copy ps-t0
ResourceDiffuse = ref ps-t0
ps-t100 = ResourceDiffuse
```

`copy` duplicates the whole texture on each draw, `ref` only points at it.
Write `ref` out: fetching a slot into a custom resource without a keyword is a `copy`.
Keep `copy` if you need the contents as they were at that draw.

### Work That Is Needed Once per Frame

A limit of one run is right only if the first run of a frame serves every later draw, as in this blur of a texture file into your own resource.
A shader that draws into the game's render target on each draw does not qualify.

```ini
[ShaderOverrideScene]
hash = 0123456789abcdef
Run = CustomShaderBlur

[ResourceSource]
filename = Source.dds

[ResourceBlurred]
type = Texture2D
width = 512
height = 512
format = R8G8B8A8_UNORM

[CustomShaderBlur]
; Faster: add this line
max_executions_per_frame = 1
vs = blur.hlsl
ps = blur.hlsl
ps-t100 = ResourceSource
od = null
o0 = set_viewport ResourceBlurred
Draw = 3, 0
```

See [Execution Limit](../scripting/ini/command-lists/README.md#execution-limit).
For a `copy`, [`max_copies_per_frame`](../scripting/ini/resources/resource-options.md#max_copies_per_frame) on the destination does the same, under the same condition.

### post Commands in TextureOverride

This example also assumes `CheckTextureOverride = ib`, written without `pre` or `post`.
Drop `post` only if the counter may change before the draw instead of after it.

```ini
[Constants]
global $helmet_draws = 0

[TextureOverrideHelmet]
hash = 12345678
; Slow: post $helmet_draws = $helmet_draws + 1
$helmet_draws = $helmet_draws + 1
```

While no `[TextureOverride*]` section has a `post` command, XXMI removes the check after the draw from every `CheckTextureOverride` line written without `pre` or `post`.
One `post` command in any loaded mod brings it back for all of them, so use `post` only for work that must follow the draw, such as restoring a slot.
A command that goes in both parts by default counts as a `post` command too: a nested `CheckTextureOverride`, `handling = abort` or `CommandListFoo = ...`.

### Match Operand Order

```ini
[FilterFace]
match_dhash = 56577a2d6a2759a8

[ShaderOverrideFace]
hash = 0123456789abcdef
; Slow: if ps-t0->Match(FilterFace | cafe86c8)
if ps-t0->Match(cafe86c8 | FilterFace)
    ps-t0 = ResourceFace
endif

[ResourceFace]
filename = Face.dds
```

`|` and `&` stop at the operand that decides the result, see [Operators](../scripting/ini/filters/slot-match.md#operators).
With the hash first, the texture with that hash is never dHashed here.

## Settings

The defaults below are the DLL's; the shipped `d3dx.ini` does not change them.

| Setting | Section | Default | Gain | Cost | Turn on when |
| --- | --- | --- | --- | --- | --- |
| `hunting` | `[Hunting]` | `0` | None, it is a development tool. | Extra work on every draw. | Only while finding hashes. |
| `cache_resource_data` | `[Rendering]` | `none` | `Store` without a readback when a copy is held. Region and spatial hashes need it or `track_region_hashes`. | RAM, and every `D3D11_MAP_WRITE_DISCARD` or `D3D11_MAP_READ_WRITE` of a listed type goes through a CPU copy. | You use `Store` or the hashes. List only the [types](../graphics/dx11/resource-data-cache.md#setting) you read. |
| `track_region_hashes` | `[Rendering]` | `0` | None. It matches meshes packed into one buffer. | Caches more buffer types and hashes buffer regions on draws. | A mod needs [region matching](../graphics/dx11/resource-data-cache.md#track-region-hashes). |
| `cache_shaders` | `[Rendering]` | `0` | Later launches skip shader work, including `[ShaderRegex]` [analysis](../graphics/dx11/shader-regex-cache.md). | Disk space. An edit to `[ShaderRegex]` rebuilds the regex cache. | You use `[ShaderRegex]` or HLSL replacements and are not editing them. |
| `shader_cache_read_ahead` | `[Rendering]` | `131072` | Fewer reads of the regex cache, with `cache_shaders = 1`. | Larger reads. | Leave as is. |
| `async_shader_regex` | `[Rendering]` | `0` | Regex analysis leaves the render thread. | The original shader is drawn until the result is ready. | Stutter when new shaders appear. |
| `async_resource_load` | `[Rendering]` | `0` | Mod files are read in the background. | Sections that name a loading file are [skipped](../graphics/dx11/async-loading.md) until it is ready. | Stutter when a mod first appears. |
| `async_frame_budget` | `[Rendering]` | `0` (no limit) | Spreads finished background results over frames. | Mods appear later. | Stutter remains with async loading on. |
| `track_texture_updates` | `[Rendering]` | `0` | `1`: none. It updates a texture hash when the game replaces the first mip. Draws and compute writes are not tracked. `2`: with `hunting` set to `1` or `2`, no hash contamination tracking. | `1`: the CPU hashes tracked texture writes. | `1`: a texture hash does not follow an update. |
| `track_implicit_index_buffers` | `[Rendering]` | `0` | None. It keeps `ib` known for draws that reuse it. | An extra index buffer bind on each indexed draw that reuses the previous one. | `CheckTextureOverride = ib` misses draws. |
| `dhash_allow_rehash` | `[Rendering]` | `0` | None. Without it, a texture changed by a `Map`, `UpdateSubresource`, `GenerateMips`, `ResolveSubresource` or copy after it was hashed has no dHash. | A new dHash and readback after a change. | A dHash filter must follow texture updates. |

## What XXMI Already Does

You do not need to work around these costs.

| Optimisation | What defeats it |
| --- | --- |
| Removes empty command lists, the `Run =` lines that call them, and `if` branches whose condition is a constant. | A condition that uses a variable is evaluated at run time. |
| Removes `CheckTextureOverride` work before or after the draw when no `[TextureOverride*]` section has commands for that side. | [One `post` command](#post-commands-in-textureoverride). |
| Finds the `[ShaderOverride*]` section when a shader is bound, not on each draw. | Nothing in an INI file. |
| Remembers which `[TextureOverride*]` sections match each resource. | A change of the resource hash repeats the hash lookup. A reload repeats everything. |
| Sends [`t` and `cb` binds](../graphics/dx11/pending-binds.md) together, so only the last bind of a slot is applied. | A command that could read the slot sends the binds at that point. |
| Caches region hashes and dHashes. | Writes to the resource. A dHash is recalculated only with `dhash_allow_rehash = 1`, and draws or compute writes into a texture never change it. |
| Reads a custom resource file when it is first needed, not at launch. | The first use pays for the read, unless `async_resource_load = 1`. |

One cost has no setting: while any `[ShaderRegex*]` section is loaded, each draw and dispatch takes a lock and does a lookup for every bound shader.
