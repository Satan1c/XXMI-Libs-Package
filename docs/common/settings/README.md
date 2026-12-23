# Global settings

These pages list the keys that XXMI reads from the `d3dx.ini` sections.
Each page covers one section and the keys that apply to the whole DLL.
Resource, shader and frame analysis settings are described in the pages linked from each section.

## Loading d3dx.ini

- The DLL reads `d3dx.ini` from the directory that holds the DLL.
- Boolean keys accept `1`, `true`, `on` or `yes` for true, and `0`, `false`, `off` or `no` for false.
- An empty value gives the key's default.
- `[Include]` loads more INI files. See [configuration.md](../configuration.md).

## Reload and restart

The reload key is `reload_config` in the `[Hunting]` section. The sample file binds it to `VK_F10` with no modifiers.
A reload reads `d3dx.ini` again and applies the keys whose Reload column says `Yes`.

The Reload column has these values. A few cells describe the behavior in words instead, such as `Enables only`.

| Value | Meaning |
|-------|---------|
| Yes | Applied on reload. |
| Restart | Read once at startup. Restart the game after changing it. |
| Next mode change | Applied the next time the game sets a display mode. |

The Sample column on each page shows the value in the sample `d3dx.ini`.

## Sections

| Section | Page | Covers |
|---------|------|--------|
| `[Logging]` | [logging.md](logging.md) | Log level, warnings and crash handling |
| `[System]` | [system.md](system.md) | Startup timing, display size and persistent variables |
| `[Input]` | [input.md](input.md) | Input blocking and the input toggle |
| `[Device]` | [device.md](device.md) | Display mode, resolution and cursor |
| `[Rendering]` | [rendering.md](rendering.md) | Hashing, caches, export and decompiler fixes |
| `[Hunting]` | [hunting.md](hunting.md) | Hunting mode and its keys |
| `[Loader]` | [loader.md](loader.md) | Target process checks |

## No effect or deprecated

`[Stereo]`, `[Profile]` and `[ConvergenceMap]` have no consumer in this repo.
Removed and deprecated keys are listed in [deprecated.md](../../scripting/ini/deprecated.md).
Each page notes the sample keys that nothing in this repo reads.

