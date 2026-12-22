# Documentation

- [BUILDING.md](BUILDING.md): how to build the DLLs and the loader.
- [common/](common/): settings and behavior shared by every graphics API.
  - [loading.md](common/loading.md): startup order, the proxy DLL and the loader.
  - [configuration.md](common/configuration.md): `d3dx.ini` and the `[Include]` section.
  - [logging.md](common/logging.md): the log file and its levels.
  - [hunting.md](common/hunting.md): hunting mode, its keys and shader marking.
  - [key-bindings.md](common/key-bindings.md): `[Key*]` and `[Preset*]` sections.
  - [persistent-variables.md](common/persistent-variables.md): values kept across game restarts.
- [scripting/ini/](scripting/ini/): the INI language.
  - [deprecated.md](scripting/ini/deprecated.md): old, ignored and removed INI lines.
- [graphics/dx11/](graphics/dx11/): DirectX 11 specific pages.
  - [frame-analysis.md](graphics/dx11/frame-analysis.md): dumping the resources of one frame.
  - [overlay.md](graphics/dx11/overlay.md): notices and the hunting display.

Put a page in `common/` when it applies to every graphics API. Put a page in `scripting/<language>/` when it describes one scripting language. Put a page in `graphics/<api>/` when it describes one graphics API. Put a page in `guides/` when it walks through a task from start to finish.
