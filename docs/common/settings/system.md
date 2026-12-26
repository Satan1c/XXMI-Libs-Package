# System settings

These keys are in the `[System]` section.

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `screen_width` | integer, 640 to 15360 | `1920` | `1920` | Fallback width for the `window_width` operand. Used when the window, resolution and render target widths are all below 640. Values outside the range use `1920`. | Yes |
| `screen_height` | integer, 480 to 8640 | `1080` | `1080` | Fallback height for the `window_height` operand. Used when the window, resolution and render target heights are all below 480. Values outside the range use `1080`. | Yes |
| `dll_initialization_delay` | integer, milliseconds | `0` | `0` | Pauses DLL initialization after the target check. | Restart |
| `config_initialization_delay` | integer, seconds | `0` | `0` | Time after launch before the config is reloaded once by itself. `d3dx.ini` is read at launch in any case. With `skip_early_includes_load` on, the `[Include]` files wait for this reload. `0` reloads at the first frame. A negative value turns this reload off. | Restart |
| `skip_early_includes_load` | bool | `true` | `1` | When true, `[Include]` files load with the reload that `config_initialization_delay` sets off. When false, or when that delay is negative, they load with the first config load. | Restart |
| `settings_auto_save_interval` | integer, seconds | `60` | `60` | How often changed persistent variables are saved. A negative value stops the timed save. A config reload still saves. | Yes |
| `clear_unknown_settings` | bool | `true` | `0` | Removes saved persistent variables that stay unknown across two reloads in a row. `0` keeps them. | Yes |
| `check_foreground_window` | bool | `false` | `1` | Passes input only while the game's window is in the foreground. | Yes |
| `additional_foreground_window` | window title | empty | not in sample | Window title that also counts as foreground when `check_foreground_window` is on. | Yes |
| `force_detect_color_space` | bool | `false` | `0` | Checks PNG custom resources for an sRGB chunk to choose the color space. | Yes |

`dll_initialization_delay`, `config_initialization_delay` and `skip_early_includes_load` work only in `d3dx.ini`. In an included file they give a warning.

## Examples

### Startup timing

`d3dx.ini` is read when the DLL starts. The included files can be loaded a number of seconds after launch instead.

```ini
[System]
config_initialization_delay = 5
skip_early_includes_load = 1
```

### Persistent variable cleanup

Set `clear_unknown_settings` to `0` to keep saved values for mods that are not loaded.
Persistent variables are described in [persistent-variables.md](../persistent-variables.md).

```ini
[System]
clear_unknown_settings = 0
settings_auto_save_interval = 30
```

### Input only in the game window

```ini
[System]
check_foreground_window = 1
additional_foreground_window = Game Launcher
```

The title is compared with the whole window title.
Removing `additional_foreground_window` clears the title at the next config reload.

## Complete example

```ini
[System]
screen_width = 1920
screen_height = 1080
dll_initialization_delay = 0
config_initialization_delay = 0
skip_early_includes_load = 1
settings_auto_save_interval = 60
clear_unknown_settings = 1
check_foreground_window = 1
force_detect_color_space = 0
```
