# Device settings

These keys are in the `[Device]` section. They apply when the game sets a display mode.

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `width` | integer | `-1` | not in sample | Width set on the display mode. Negative keeps the game's width. | Next mode change |
| `height` | integer | `-1` | not in sample | Height set on the display mode. Negative keeps the game's height. | Next mode change |
| `refresh_rate` | integer | `-1` | not in sample | Refresh rate set on the display mode. Negative keeps the game's rate. | Next mode change |
| `full_screen` | integer | `-1` | `0` | Above `0` sets `Windowed` to false when the swap chain is created, which forces full screen. `2` also installs a `SetWindowPos` hook. `toggle_full_screen` negates the value. | Next mode change |
| `get_resolution_from` | `swap_chain`, `depth_stencil` | none | `swap_chain` | Where the resolution comes from. `swap_chain` reads the size on swap chain resize. `depth_stencil` reads it when a depth stencil is created or resized. Unset means no source. A reload changes the source at the next capture. | Yes |
| `hide_cursor` | bool | `false` | `0` | Hides the hardware cursor. | Yes |
| `toggle_full_screen` | key binding | none | not in sample | Key that toggles full screen. | Yes |
| `force_full_screen_on_key` | key binding | none | not in sample | Key that forces full screen. | Yes |

## Examples

### Set a fixed resolution

```ini
[Device]
width = 2560
height = 1440
```

### Toggle full screen with a key

```ini
[Device]
toggle_full_screen = no_modifiers VK_F11
```

## Complete example

```ini
[Device]
full_screen = 0
get_resolution_from = swap_chain
hide_cursor = 0
toggle_full_screen = no_modifiers VK_F11
```
