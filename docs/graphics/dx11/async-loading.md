# Asynchronous Loading

With `async_resource_load = 1`, custom resource files are read on a background thread instead of on the render thread.
With `async_shader_regex = 1`, a shader that misses the [shader regex cache](shader-regex-cache.md) is analyzed on that thread too.

The keys are in the `[Rendering]` section of `d3dx.ini`.
They are read at startup and on each config reload (F10 in the shipped `d3dx.ini`).

## Settings

| Key | Default | Description |
|-----|---------|-------------|
| `async_resource_load` | `0` | `1` reads the files of `[Resource]` sections on a background thread. |
| `async_shader_regex` | `0` | `1` analyzes a `[ShaderRegex]` cache miss on a background thread. |
| `async_frame_budget` | `0` | Maximum number of finished background results applied per frame. `0` is no limit. A negative value is set to `0`, with a warning. |

## Turning it on

To load a mod's files on the background thread, set `async_resource_load`. `async_frame_budget` spreads the finished results over several frames:

```ini
[Rendering]
async_resource_load = 1
async_frame_budget = 1
```

- Nothing is preloaded at launch. The first use of a section or resource starts the reads of every file it can reach.
- At most one finished result is applied in each frame.

## Which resources load in the background

`async_resource_load` applies to `[Resource]` sections with a `filename`.
Each file is read on the background thread, then the resource is created on the render thread.

Files declared in one INI namespace form a group, separately for buffers and for textures.
INI files that share a `namespace =` value share their groups.
The first use of one member starts the reads of the whole group.
The group is applied only when all of its files are read.
Pool elements are read one by one.

A file that cannot be read counts as finished, so it does not hold back its group.

## What a draw sees before the load completes

The game's draw or dispatch is never held back.

A section that can reach a loading resource by name is held: its whole command list is skipped until all of those files are finished.
The resource can be reached directly, through `Run =`, through a custom shader or from inside an `if` block.
The draw then runs with the game's own bindings.

These are held:

- `[CommandList]` sections. A `[CustomShader]` section is not held itself; the section that runs it is held for its files.
- `[ShaderOverride]`, `[TextureOverride]` and `[ShaderRegex]` sections.
- The `[Constants]`, `[Present]` and `[Clear...]` sections, separately for each INI namespace.

A held section skips all of its commands, including `handling = skip` and both its `pre` and `post` commands.
`[Key]` and `[Preset]` sections are not held, but a `[CommandList]` that they run is.
A held `[Constants]` section runs once after its files finish.

`CheckTextureOverride` does not hold the calling section.
The matched `[TextureOverride]` section is held on its own.

A resource chosen at run time, such as `PoolFoo[$i]` or a pool range, does not hold a section.
While its source is loading, an assignment from it keeps the current destination binding.

## Shader regex analysis

With `async_shader_regex = 1`, the background thread disassembles, matches, reassembles and creates a shader that is not in the cache.
A shader found in the cache is patched at once on the render thread.

A shader is queued when a draw or dispatch first uses it.
Until the result is applied:

- The game draws with the original shader. After a config reload, it draws with the patched shader from before the reload. The wait has no time limit.
- The command lists and `filter_index` of the `[ShaderRegex]` sections with patterns for its shader model are not active. The same goes for a section without patterns whose name sorts after one with patterns.

A finished result is applied on a later draw or dispatch that uses the shader.
Background jobs run one at a time in the order they were queued, but results are applied in the order the shaders are next used.

A matching section without patterns applies at once on the render thread, unless the name of a section with patterns for the same shader model sorts before it.

A result that is not applied before a config reload is dropped, and the shader is analyzed again.
A failed analysis logs `Exception while applying ShaderRegex patches to <type> <hash>` as a warning.
These overlay warnings also mean that the patched shader could not be made, and the game keeps its own shader:

- `Assembling ShaderRegex replacement failed for <hash>-<type> (hr=0x...)`
- `Error assembling ShaderRegex patched <hash>-<type>`
- `Creating ShaderRegex replacement failed for <hash>-<type> (hr=0x...)`

See [PCRE2 JIT for ShaderRegex](pcre2-jit.md) for how patterns are matched.

## Frame budget

`async_frame_budget` limits how many finished results are applied in one frame.
A result over the limit waits for a later frame.

- A file group counts once. The buffers and the textures of one namespace are two groups.
- A resource that is read on its own counts once.
- A shader analysis result counts once. Resources and shaders share the limit.

## Log and overlay messages

| Message | Meaning |
|---------|---------|
| `Reading custom resource <file> in the background` | The read was queued. Level `info`. |
| `Loading custom resource <file> as DDS, bind_flags=0x<flags>` (or `as WIC`) | A texture file is read and the resource is being created. Level `info`. |
| `Holding [<section>] until <N> custom resource file(s) finish loading` | A section is held. Logged once for each held section, at `info`. For `[Constants]`, `[Present]` and the clear sections, `<section>` is `[<name>] <namespace>`. |
| `Failed to load custom texture resource <file>: <error> - [<section>]` | A texture file failed to load. Shown in the overlay. |
| `Failed to load custom buffer resource <file>: <error> - [<section>]` | A buffer file could not be opened. Shown in the overlay. |
| `Error reading custom buffer from file <file>` | A buffer file was opened but not read in full. Shown in the overlay. |
| `Background job failed: <error>` | A background job stopped with an exception. Level `warning`. |

The performance monitor summary also shows the line `Async applied/deferred checks`, with two counts per frame.
