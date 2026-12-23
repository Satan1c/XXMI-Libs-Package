# Documentation

- [BUILDING.md](BUILDING.md): how to build the DLLs and the loader.
- [common/](common/): settings and behavior shared by every graphics API.
  - [loading.md](common/loading.md): startup order, the proxy DLL and the loader.
  - [configuration.md](common/configuration.md): `d3dx.ini` and the `[Include]` section.
  - [logging.md](common/logging.md): the log file and its levels.
  - [hunting.md](common/hunting.md): hunting mode, its keys and shader marking.
  - [key-bindings.md](common/key-bindings.md): `[Key*]` and `[Preset*]` sections.
  - [persistent-variables.md](common/persistent-variables.md): values kept across game restarts.
  - [diagnostics.md](common/diagnostics.md): timing and performance output.
  - [troubleshooting/error-messages.md](common/troubleshooting/error-messages.md): Windows error codes.
  - [troubleshooting/limit-errors-and-warnings.md](common/troubleshooting/limit-errors-and-warnings.md): limit errors and warnings.
  - [troubleshooting/text-encoding.md](common/troubleshooting/text-encoding.md): non-ASCII text in INI files.
- [scripting/ini/](scripting/ini/): the INI language.
  - [deprecated.md](scripting/ini/deprecated.md): old, ignored and removed INI lines.
  - [command-lists](scripting/ini/command-lists/README.md): recursion and execution limits, proxy command lists.
  - [expressions/ini-params.md](scripting/ini/expressions/ini-params.md): indexed IniParams.
  - [expressions/limits.md](scripting/ini/expressions/limits.md): size limits of expressions, pools, paths and INI values.
  - [filters/match-syntax.md](scripting/ini/filters/match-syntax.md): the value syntax of `match_` options.
  - [filters/slot-match.md](scripting/ini/filters/slot-match.md): testing a slot against filters and hashes.
  - [pools/filter-pools.md](scripting/ini/pools/filter-pools.md): pools keyed by filters.
  - [pools/threads.md](scripting/ini/pools/threads.md): pools used from several threads.
  - [resources/resource-options.md](scripting/ini/resources/resource-options.md): `max_copies_per_frame`, `color_space` and `uav_counter`.
  - [sounds](scripting/ini/sounds/README.md): playing WAV, MP3 and AAC files from an INI.
- [graphics/dx11/](graphics/dx11/): DirectX 11 specific pages.
  - [frame-analysis.md](graphics/dx11/frame-analysis.md): dumping the resources of one frame.
  - [overlay.md](graphics/dx11/overlay.md): notices and the hunting display.
  - [async-loading.md](graphics/dx11/async-loading.md): background file reads and regex analysis.
  - [creation-log.md](graphics/dx11/creation-log.md): the log lines of shader creation.
  - [dxbc-bounds-checks.md](graphics/dx11/dxbc-bounds-checks.md): validation of shader bytecode.
  - [pcre2-jit.md](graphics/dx11/pcre2-jit.md): JIT compilation of `[ShaderRegex]` patterns.
  - [pending-binds.md](graphics/dx11/pending-binds.md): how slot binds are batched.
  - [resource-data-cache.md](graphics/dx11/resource-data-cache.md): buffer copies kept in RAM.
  - [shader-regex-cache.md](graphics/dx11/shader-regex-cache.md): stored `[ShaderRegex]` results.
- [guides/](guides/): step-by-step tasks.
  - [performance.md](guides/performance.md): tuning the frame rate.

Put a page in `common/` when it applies to every graphics API. Put a page in `scripting/<language>/` when it describes one scripting language. Put a page in `graphics/<api>/` when it describes one graphics API. Put a page in `guides/` when it walks through a task from start to finish.
