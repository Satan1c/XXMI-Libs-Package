# XXMI DLL

**XXMI DLL** is a fork of [3Dmigoto](https://github.com/bo3b/3Dmigoto/), a Direct3D 11 modding tool, developed as part of the **XXMI Project** by the [AGMG Community](https://discord.gg/agmg).

It provides rendering hooks, extensive graphics pipeline state tracking and an extended INI scripting environment. These capabilities make it a core component of the [XXMI Launcher](https://github.com/SpectrumQT/XXMI-Launcher/), enabling modding of XXMI-supported games and other compatible Direct3D 11 applications.

The project builds upon the original 3Dmigoto codebase with extensive architectural changes, performance optimizations, compatibility improvements and new functionality.

## Extended INI Language

XXMI DLL significantly extends the original 3DMigoto INI scripting system with new language constructs, runtime functionality and GPU resource manipulation capabilities.

- **Expressions:** Extended operators, HLSL-style mathematical and procedural functions, binary and enumeration literals.
- **Variables & Command Lists:** Expression-based initialization, locked variables, proxy references, chaining and callbacks.
- **Runtime Parameters:** Frame, draw call, dispatch, timing and FPS information.
- **Commands:** GPU readback into variables (`Store`, or `store_async` without waiting), texture snapshots and restoration, and sound playback (`Play`, `Stop`).
- **Resources:** Resource metadata, hashing, buffer regions, dynamic slot indexing, slot ranges, the game's own slot bindings (`src-ps-t0`) and Stream Output.
- **Pools:** Indexed resource and variable storage with Ring, Static, FIFO, Spatial and Filter index types.
- **Filters:** Texture identification and replacement by dHash, with a configurable confidence and format restrictions, and `->Match()` to test a slot against filters and hashes.
- **Input Layouts:** Vertex element format and offset overrides.

## Runtime and Compatibility

- INI texture and constant buffer binds are recorded and sent to Direct3D 11 together, so only the last bind of each slot is applied ([Pending binds](docs/graphics/dx11/pending-binds.md)).
- Improved compatibility with third-party overlays.
- NVIDIA Smooth Motion support.
- The DLL is built as C++20.

## Other Features

* Periodic auto-saving of persistent variables to `d3dx_user.ini` (every minute by default).
* UTF-8 support for file paths and namespaces.
* [Sounds](docs/scripting/ini/sounds/README.md): WAV, MP3, AAC, M4A and WMA files played from an INI.
* [Shader regex](docs/scripting/ini/sections/shader-regex.md): PCRE2 patches of shader assembly, with a [cache](docs/graphics/dx11/shader-regex-cache.md) of the results.
* [Asynchronous loading](docs/graphics/dx11/async-loading.md) of resource files and shader regex results, off by default.
* [Resource data cache](docs/graphics/dx11/resource-data-cache.md): buffer copies in RAM that spare a GPU readback, off by default.
* [Hunting](docs/common/hunting.md), [frame analysis](docs/common/frame-analysis.md) and [diagnostics](docs/common/diagnostics.md) for finding shaders, dumping a frame and measuring INI cost.
* `cmd_Decompiler`, a standalone shader decompiler, disassembler and assembler. The solution and the release zip do not include it: add `HLSLDecompiler/cmd_Decompiler/cmd_Decompiler.vcxproj` to the solution and build it, then run it with `--help` for the options.

## Documentation

- [Documentation index](docs/README.md): every page, grouped by task.
- [Getting started](docs/guides/getting-started.md): build a first mod.
- [Examples](docs/scripting/ini/examples/README.md): practical INI scripts that combine several features.
- [Settings reference](docs/common/settings/README.md): the keys in `d3dx.ini`.
- [INI language](docs/scripting/ini/README.md): [Sections](docs/scripting/ini/sections/README.md), [Expressions](docs/scripting/ini/expressions/README.md), [Variables](docs/scripting/ini/variables/README.md), [Commands](docs/scripting/ini/commands/README.md), [Command Lists](docs/scripting/ini/command-lists/README.md), [Runtime Parameters](docs/scripting/ini/parameters/README.md), [Resources](docs/scripting/ini/resources/README.md), [Input Layouts](docs/scripting/ini/input-layouts/README.md), [Filters](docs/scripting/ini/filters/README.md), [Pools](docs/scripting/ini/pools/README.md), [Sounds](docs/scripting/ini/sounds/README.md) and [Deprecated and Removed Features](docs/scripting/ini/deprecated.md).
- [DirectX 11](docs/graphics/dx11/README.md): shaders, resource binds and the loader.

## Building from Source

See [Building XXMI DLL](docs/BUILDING.md) for prerequisites and build instructions.

## Special Thanks

- Chiri, [Bo3b](https://github.com/bo3b), [DarkStarSword](https://github.com/DarkStarSword) — for the monumental work behind the original 3dmigoto.
- [SilentNightSound](https://github.com/SilentNightSound) — for pioneering AGMG D3D modding and introducing foundational GIMI DLL features.
- [SinsOfSeven](https://github.com/SinsOfSeven) — for input on architecture decisions and original source analysis.
- [Satan1c](https://github.com/Satan1c) — for a lot of DLL feature and optimization additions.
- [Nurarihyon](https://github.com/NurarihyonMaou), [Scyll](https://gamebanana.com/members/2644630) — for contributions and optimization insights.
- [Leotorrez](https://github.com/leotorrez) & [Gustav0](https://github.com/Seris0/Gustav0) — for extensive testing and tireless listening to community feedback.
