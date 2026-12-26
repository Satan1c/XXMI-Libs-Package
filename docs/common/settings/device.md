# Device settings

These keys are in the `[Device]` section. The size, refresh rate and full screen keys apply when the game creates a swap chain or changes the display mode.

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `width` | integer | `-1` | commented out | Width set on the display mode. Negative keeps the game's width. | Next mode change |
| `height` | integer | `-1` | commented out | Height set on the display mode. Negative keeps the game's height. | Next mode change |
| `refresh_rate` | integer | `-1` | commented out | Refresh rate set on the display mode. Negative keeps the game's rate. | Next mode change |
| `full_screen` | integer | `-1` | `0` | Above `0` sets `Windowed` to false when the swap chain is created, which forces full screen. The game's later changes of the full screen state are forced too. `2` also ignores the game's `SetWindowPos` calls. Pressing `toggle_full_screen` changes `0` to `1` and negates other values. | Next mode change |
| `get_resolution_from` | `swap_chain`, `depth_stencil` | none | `swap_chain` | Where the resolution comes from. `swap_chain` reads the size that the game asks for when it creates or resizes the swap chain. If the game passes 0 for the width or height, both come from the size that DXGI chose. `depth_stencil` reads it when the game creates a depth texture of at least 640x480 that is not square. Unset means no source. A reload changes the source at the next capture. | Yes |
| `hide_cursor` | bool | `false` | `0` | Hides the hardware cursor. | Yes |
| `toggle_full_screen` | key binding | none | commented out | Turns forcing of full screen on and off, at the next mode change. | Yes |
| `force_full_screen_on_key` | key binding | none | commented out | Switches to exclusive full screen at once. | Yes |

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
