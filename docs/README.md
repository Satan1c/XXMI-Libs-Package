# Documentation

## Where to start

- New modder: [Getting started](guides/getting-started.md), then the [guides](guides/README.md) in order and the [examples](scripting/ini/examples/README.md).
- Looking up a key or command: [Commands](scripting/ini/commands/README.md), [Expressions](scripting/ini/expressions/README.md), [Settings](common/settings/README.md). Old or removed lines are in [Deprecated](scripting/ini/deprecated.md).
- Fixing a broken mod: [Debug a mod](guides/debug-a-mod.md), [Logging](common/logging.md), [Hunting](common/hunting.md) and the [troubleshooting](common/troubleshooting/error-messages.md) pages.
- Launcher author: [Loading](common/loading.md), [Configuration](common/configuration.md) and [Loader exports](graphics/dx11/loader-exports.md).

## Guides

Step-by-step tasks. Read them in the order of the [guide list](guides/README.md).

- [getting-started.md](guides/getting-started.md): build a small mod and check that XXMI loads it.
- [replace-a-texture.md](guides/replace-a-texture.md): replace a texture that a pixel shader reads.
- [replace-a-mesh.md](guides/replace-a-mesh.md): replace the vertex and index buffers of a mesh and draw it.
- [edit-a-shader.md](guides/edit-a-shader.md): edit a marked game shader and reload it without a restart.
- [toggles-and-variants.md](guides/toggles-and-variants.md): cycle a value with a key and read it in a shader.
- [custom-shader-pass.md](guides/custom-shader-pass.md): run a custom pixel shader declared in INI.
- [shader-regex-patch.md](guides/shader-regex-patch.md): patch shader assembly with a regular expression.
- [track-objects-with-pools.md](guides/track-objects-with-pools.md): store one buffer per object and read it on the next frame.
- [play-sounds.md](guides/play-sounds.md): play and stop a sound from keys.
- [debug-a-mod.md](guides/debug-a-mod.md): find out why a mod does not work.
- [performance.md](guides/performance.md): find expensive INI lines and tune the frame rate.

## Examples

Complete INI scripts that combine several features. The [examples index](scripting/ini/examples/README.md) lists them with their difficulty.

- [cycle-outfits.md](scripting/ini/examples/cycle-outfits.md): cycle texture variants and keep the choice after a restart.
- [hold-to-preview.md](scripting/ini/examples/hold-to-preview.md): show a texture variant while a key is held.
- [hide-draw-by-index-range.md](scripting/ini/examples/hide-draw-by-index-range.md): skip one part of a mesh by its index range.
- [conditional-draw.md](scripting/ini/examples/conditional-draw.md): choose a vertex buffer by the index count of a draw.
- [sound-on-toggle.md](scripting/ini/examples/sound-on-toggle.md): play a sound when a toggle turns a feature on.
- [sound-pool.md](scripting/ini/examples/sound-pool.md): play the song that a variable picks, after a lead-in.
- [dump-on-key.md](scripting/ini/examples/dump-on-key.md): save a copied buffer to the frame analysis folder.
- [binary-flags.md](scripting/ini/examples/binary-flags.md): store up to 24 on/off flags in one variable.
- [buffer-from-data.md](scripting/ini/examples/buffer-from-data.md): define a lookup buffer inside the INI file.
- [copy-render-target.md](scripting/ini/examples/copy-render-target.md): copy render target `o0` and bind the copy in a later draw.
- [compute-pass.md](scripting/ini/examples/compute-pass.md): run a compute shader once per frame and read its buffer in a draw.
- [constant-buffer-region.md](scripting/ini/examples/constant-buffer-region.md): bind a window of a large constant buffer.
- [slot-range-capture.md](scripting/ini/examples/slot-range-capture.md): capture a range of texture slots for one draw.
- [slot-scan.md](scripting/ini/examples/slot-scan.md): find the slot that holds a texture of a given format.
- [gpu-readback.md](scripting/ini/examples/gpu-readback.md): read a GPU value into INI with `Store`.
- [per-object-state.md](scripting/ini/examples/per-object-state.md): keep the previous transform of each instance.
- [pool-based-tracker.md](scripting/ini/examples/pool-based-tracker.md): keep the results of the last two frames in a pool.
- [command-list-callbacks.md](scripting/ini/examples/command-list-callbacks.md): let other mods hook into a shared library.
- [custom-textures-filtering.md](scripting/ini/examples/custom-textures-filtering.md): replace a texture by dHash similarity.

## Settings

The keys that XXMI reads from `d3dx.ini`, one page per section. The `[Include]` keys are in [configuration.md](common/configuration.md).

- [README.md](common/settings/README.md): the settings index.
- [device.md](common/settings/device.md): `[Device]` keys for display modes.
- [loader.md](common/settings/loader.md): `[Loader]` keys.
- [system.md](common/settings/system.md): `[System]` keys.
- [logging.md](common/settings/logging.md): `[Logging]` keys.
- [input.md](common/settings/input.md): `[Input]` keys.
- [hunting.md](common/settings/hunting.md): `[Hunting]` keys.
- [rendering.md](common/settings/rendering.md): `[Rendering]` keys, including shader and texture hashing.

## Workflows

Day-to-day tasks while a mod runs.

- [hunting.md](common/hunting.md): step through the shaders and buffers of a scene and mark one.
- [frame-analysis.md](common/frame-analysis.md): write the resources of one frame to disk.
- [live-reload.md](common/live-reload.md): apply config and shader changes while the game runs.
- [diagnostics.md](common/diagnostics.md): timing output for config reloads and frames.
- [persistent-variables.md](common/persistent-variables.md): keep a variable across game restarts.

## Common

Settings and behavior that apply to every graphics API.

- [BUILDING.md](BUILDING.md): build the DLLs and the loader from source.
- [configuration.md](common/configuration.md): `d3dx.ini` and the `[Include]` section.
- [loading.md](common/loading.md): startup order, the proxy DLL and the loader.
- [logging.md](common/logging.md): the log file and its levels.
- [key-bindings.md](common/key-bindings.md): `[Key*]` and `[Preset*]` sections.
- [troubleshooting/error-messages.md](common/troubleshooting/error-messages.md): Windows error codes in messages.
- [troubleshooting/limit-errors-and-warnings.md](common/troubleshooting/limit-errors-and-warnings.md): limit errors and warnings.
- [troubleshooting/text-encoding.md](common/troubleshooting/text-encoding.md): non-ASCII text in INI files.

## INI language

- [README.md](scripting/ini/README.md): overview of the extended INI language.
- [deprecated.md](scripting/ini/deprecated.md): old, ignored and removed INI lines.
- [command-lists/README.md](scripting/ini/command-lists/README.md): recursion limit, execution limit and proxy command lists.
- [parameters/README.md](scripting/ini/parameters/README.md): runtime parameters such as `FRAME_NUMBER`.
- [input-layouts/README.md](scripting/ini/input-layouts/README.md): overrides for vertex input-layout elements.

## INI sections

- [README.md](scripting/ini/sections/README.md): section types and how the parser matches them.
- [file-structure.md](scripting/ini/sections/file-structure.md): headers, keys, comments, includes and namespaces.
- [constants-and-present.md](scripting/ini/sections/constants-and-present.md): `[Constants]` and the command lists run at fixed frame points.
- [key-and-preset.md](scripting/ini/sections/key-and-preset.md): `[Key]` and `[Preset]` sections.
- [texture-override.md](scripting/ini/sections/texture-override.md): match a texture or buffer and change it.
- [shader-override.md](scripting/ini/sections/shader-override.md): command lists for draws that use a shader hash.
- [custom-shader.md](scripting/ini/sections/custom-shader.md): replace shader stages and set pipeline state.
- [shader-regex.md](scripting/ini/sections/shader-regex.md): rewrite shader disassembly with a PCRE2 pattern.

## Commands

- [README.md](scripting/ini/commands/README.md): the command syntax and the phases `pre` and `post`.
- [draw.md](scripting/ini/commands/draw.md): draw and dispatch commands.
- [run.md](scripting/ini/commands/run.md): run a command list, custom shader or preset, and the run limits.
- [sound.md](scripting/ini/commands/sound.md): `Play` and related sound commands.
- [state.md](scripting/ini/commands/state.md): snapshot and restore texture state and GPU reads.
- [copy.md](scripting/ini/commands/copy.md): copy resources and clear them.
- [handling.md](scripting/ini/commands/handling.md): skip the game's draw call or stop the command lists.
- [flow.md](scripting/ini/commands/flow.md): `if`, `elif`, `else` and other flow control.
- [debug.md](scripting/ini/commands/debug.md): `analyse_options` and `Dump` for frame analysis.

## Expressions and variables

- [README.md](scripting/ini/expressions/README.md): the expression system.
- [operands.md](scripting/ini/expressions/operands.md): the keyword names an expression reads.
- [shader-operands.md](scripting/ini/expressions/shader-operands.md): `vs` to `cs`, the value and declared slots of a bound shader.
- [operators.md](scripting/ini/expressions/operators.md): operators and their precedence.
- [functions.md](scripting/ini/expressions/functions.md): HLSL-style functions.
- [literals.md](scripting/ini/expressions/literals.md): binary and enumeration literals.
- [ini-params.md](scripting/ini/expressions/ini-params.md): indexed IniParams.
- [limits.md](scripting/ini/expressions/limits.md): size limits of expressions, pools, paths and INI values.
- [variables/README.md](scripting/ini/variables/README.md): declaring and assigning INI variables.

## Resources

- [README.md](scripting/ini/resources/README.md): custom resources and when to use them.
- [resource-declaration.md](scripting/ini/resources/resource-declaration.md): the keys of a `[Resource]` section.
- [resource-options.md](scripting/ini/resources/resource-options.md): `max_copies_per_frame`, `color_space` and `uav_counter`.
- [resource-metadata.md](scripting/ini/resources/resource-metadata.md): `@` and `->` on resources.
- [resource-regions.md](scripting/ini/resources/resource-regions.md): byte ranges of a buffer.
- [buffer-resizing.md](scripting/ini/resources/buffer-resizing.md): resize vertex and structured buffers.
- [slot-indexing.md](scripting/ini/resources/slot-indexing.md): slot numbers given as expressions or ranges.
- [game-bindings.md](scripting/ini/resources/game-bindings.md): `src-ps-t0` and the other slots as the game bound them.
- [stream-output.md](scripting/ini/resources/stream-output.md): the `so0` to `so3` stream output slots.

## Pools

- [README.md](scripting/ini/pools/README.md): indexed storage for resources, variables and sounds.
- [declaration.md](scripting/ini/pools/declaration.md): declaring a `[Pool]` section.
- [indexing.md](scripting/ini/pools/indexing.md): `pool_index_type` and how elements are picked.
- [variables.md](scripting/ini/pools/variables.md): variables stored in pool elements.
- [resources.md](scripting/ini/pools/resources.md): the template resource and resource elements.
- [pool-metadata.md](scripting/ini/pools/pool-metadata.md): `@` and `->` on pools.
- [pool-operations.md](scripting/ini/pools/pool-operations.md): operations on a whole pool.
- [sounds.md](scripting/ini/pools/sounds.md): sounds in pool elements, played by index.
- [threads.md](scripting/ini/pools/threads.md): pools used from several threads.
- [filter-pools.md](scripting/ini/pools/filter-pools.md): pools keyed by filters.

## Filters

- [README.md](scripting/ini/filters/README.md): reusable criteria that identify resources.
- [filter-declaration.md](scripting/ini/filters/filter-declaration.md): declaring a `[Filter]` section.
- [filter-metadata.md](scripting/ini/filters/filter-metadata.md): `@` and `->` on filters.
- [filter-operations.md](scripting/ini/filters/filter-operations.md): filter references and operations on a filter.
- [match-syntax.md](scripting/ini/filters/match-syntax.md): the value syntax of `match_` options.
- [slot-match.md](scripting/ini/filters/slot-match.md): `->Match()` for a slot against filters and hashes.
- [texture-filtering.md](scripting/ini/filters/texture-filtering.md): replace textures by visual similarity.
- [texture-filtering-advanced.md](scripting/ini/filters/texture-filtering-advanced.md): how `match_confidence` compares fingerprints.

## Sounds

- [README.md](scripting/ini/sounds/README.md): play WAV, MP3, AAC, M4A and WMA files from an INI.

## DirectX 11

- [README.md](graphics/dx11/README.md): the DirectX 11 pages.
- [shader-fixes.md](graphics/dx11/shader-fixes.md): replacement shaders in the ShaderFixes folder.
- [ini-params-in-shaders.md](graphics/dx11/ini-params-in-shaders.md): reading `[Constants]` values in shaders.
- [binding-slots.md](graphics/dx11/binding-slots.md): slot numbers for each shader stage.
- [unordered-access-views.md](graphics/dx11/unordered-access-views.md): UAV resources and `u` slots.
- [pending-binds.md](graphics/dx11/pending-binds.md): how slot binds are batched.
- [frame-analysis.md](graphics/dx11/frame-analysis.md): DirectX 11 specifics of frame analysis.
- [overlay.md](graphics/dx11/overlay.md): notices and the hunting display.
- [creation-log.md](graphics/dx11/creation-log.md): log lines of shader and 3D texture creation.
- [async-loading.md](graphics/dx11/async-loading.md): background file reads and regex analysis.
- [resource-data-cache.md](graphics/dx11/resource-data-cache.md): buffer copies kept in RAM.
- [shader-regex-cache.md](graphics/dx11/shader-regex-cache.md): stored `[ShaderRegex]` results.
- [pcre2-jit.md](graphics/dx11/pcre2-jit.md): JIT compilation of `[ShaderRegex]` patterns.
- [dxbc-bounds-checks.md](graphics/dx11/dxbc-bounds-checks.md): checks on shader bytecode sizes and offsets.
- [loader-exports.md](graphics/dx11/loader-exports.md): DLL exports for launchers and injectors.

## Where new pages go

Put a page in `common/` when it applies to every graphics API. Put a key reference for one `d3dx.ini` section in `common/settings/`. Put a page in `scripting/<language>/` when it describes one scripting language. Put a complete INI script in `scripting/ini/examples/`. Put a page in `graphics/<api>/` when it describes one graphics API. Put a page in `guides/` when it walks through a task from start to finish.
