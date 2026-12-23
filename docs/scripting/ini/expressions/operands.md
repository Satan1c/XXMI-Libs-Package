# Operands

Operands are the names an expression reads. Each name below is a keyword. Names that need a target, such as `ResourceFoo->width`, are covered by their own pages.

## Core Values

| Name | Value |
| --- | --- |
| `res_width`, `res_height` | Game resolution. |
| `time` | Seconds since the DLL started, updated on each `Present`. |
| `frame_number` | Current frame number. |
| `hunting` | Hunting mode, as an integer. |
| `frame_time` | Seconds between the last two `Present` calls. Read only inside command lists. |
| `fps` | Frames per second, from an exponential moving average of the frame time. Read only inside command lists. |
| `frame_analysis` | Frame analysis state. Read only inside command lists. |
| `sli`, `stereo_active`, `stereo_available` | Unsupported. They parse, but always read `0`. |

## Command List State

These read the state of the draw or dispatch call that is running. Use them inside command lists.

| Name | Value |
| --- | --- |
| `vertex_count`, `index_count`, `instance_count`, `first_vertex`, `first_index`, `first_instance` | Draw arguments. Read `0` when there is no draw call. |
| `thread_group_count_x`, `thread_group_count_y`, `thread_group_count_z` | Dispatch arguments. Read `0` when there is no dispatch call. |
| `indirect_offset`, `draw_type`, `draw_number`, `dispatch_number` | Draw and dispatch identity. |
| `rt_width`, `rt_height` | Size in pixels of the first render target. `-1` when no render target view is set. |
| `window_width`, `window_height` | Client area size in pixels. When the window size is unknown, the value falls back to `res_width`, then to the render target width, then to a fixed size. |
| `cursor_showing` | `1` when the cursor is shown, otherwise `0`. |
| `cursor_screen_x`, `cursor_screen_y` | Cursor position in screen pixels. |
| `cursor_window_x`, `cursor_window_y` | Cursor position in client area pixels. |
| `cursor_x`, `cursor_y` | Cursor position divided by the window size. Uses the screen position when the window position is unknown, and `0` when neither is known. |
| `cursor_hotspot_x`, `cursor_hotspot_y` | Hotspot of the cursor icon. |

## Scissor Rectangles

`scissor_left`, `scissor_top`, `scissor_right` and `scissor_bottom` read scissor rectangle 0. A rectangle index goes between `scissor` and the side, as in `scissor0_top`. Indexes go up to 15.

## Resource Filter

`resource_filter` on its own reads `0`. Filter operands read the filter sections of [texture filtering](../filters/texture-filtering.md):

| Form | Value |
| --- | --- |
| `@FilterFoo` | Identity of the filter, encoded as a float. `0` when the filter is missing or empty. |
| `FilterFoo->format` | Match format of the filter, as a `DXGI_FORMAT` number. |
| `FilterFoo->confidence` | Match confidence of the filter. |

`FilterFoo` with no `@` and no member reads `0`.

## Other

| Name | Value |
| --- | --- |
| `effective_dpi` | DPI of the window's monitor. `96` when it cannot be read. |

## Related Operands

- Shader stages, such as `ps` and `ps->srv_type(0)`: [shader operands](shader-operands.md).
- Indexed IniParams, such as `x[row]`: [IniParams](ini-params.md).
- Resource members, such as `ResourceFoo->width`: [resource metadata](../resources/resource-metadata.md).
- Sound properties, such as `SoundFoo->volume`: [sounds](../sounds/README.md).
- Pool variables and filter values: [pool variables](../pools/variables.md) and [filters](../filters/texture-filtering.md).

## Example

```ini
[CommandListScale]
local $scale = window_width / res_width
x0 = $scale
```

This sets `x0` to the ratio of the window width to the game resolution width.
