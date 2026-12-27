# Operands

Operands are the names an expression reads. Each name below is a keyword. Names that need a target, such as `ResourceFoo->width`, are covered by their own pages.

## Core Values

| Name | Value |
| --- | --- |
| `res_width`, `res_height` | Game resolution, taken from the swap chain or the depth buffer as `[Device] get_resolution_from` selects. `-1` until it is known, and always when that key is not set. |
| `time` | Seconds since the DLL started, updated on each `Present`. |
| `frame_number` | Number of `Present` calls since the DLL started. |
| `hunting` | Hunting mode: `0` off, `1` on, `2` available but switched off with `toggle_hunting`. |
| `frame_time` | Seconds between the last two `Present` calls. Read in command lists and in key and preset conditions. It is `0` in the first frame. |
| `fps` | Frames per second, from an exponential moving average of the frame time. Read only inside command lists. |
| `frame_analysis` | `1` while a frame analysis runs, otherwise `0`. Read only inside command lists. |
| `sli`, `stereo_active`, `stereo_available` | Unsupported. They parse, but always read `0`. |

`time`, `frame_time` and `frame_number` can be used in the initializer of a global. `res_width`, `res_height` and `effective_dpi` cannot: assign them in a command list. `hunting` works in an initializer only while hunting is off, where it is `0`.

## Command List State

These read the state of the draw or dispatch call that is running. Use them inside command lists.

| Name | Value |
| --- | --- |
| `vertex_count`, `index_count`, `instance_count`, `first_vertex`, `first_index`, `first_instance` | Draw arguments. Read `0` when there is no draw call, and for indirect draws and `DrawAuto`, whose counts only the GPU knows. |
| `thread_group_count_x`, `thread_group_count_y`, `thread_group_count_z` | Dispatch arguments. Read `0` when there is no dispatch call, and for `DispatchIndirect`. |
| `draw_type` | Kind of the running call: `0` none, `1` Draw, `2` DrawIndexed, `3` DrawInstanced, `4` DrawIndexedInstanced, `5` DrawInstancedIndirect, `6` DrawIndexedInstancedIndirect, `7` DrawAuto, `8` Dispatch, `9` DispatchIndirect. |
| `draw_number`, `dispatch_number` | Number of the draw or dispatch call on this device context since the last `Present`. The first call is `1`. On a deferred context the count restarts after each finished command list. |
| `indirect_offset` | Byte offset of the arguments in the indirect buffer. `0` for a direct call. |
| `rt_width`, `rt_height` | Size in pixels of the first render target, at the mip level that is bound. `-1` when no render target view is set, or when the view is of a buffer. |
| `window_width`, `window_height` | Client area size in pixels. A width below 640 or a height below 480 is not used. The value then comes from the first of these that is large enough: `res_width` / `res_height`, the render target size, `[System] screen_width` / `screen_height` (default 1920 and 1080). |
| `cursor_showing` | `1` when the cursor is shown, otherwise `0`. |
| `cursor_screen_x`, `cursor_screen_y` | Cursor position in screen pixels. |
| `cursor_window_x`, `cursor_window_y` | Cursor position in client area pixels. |
| `cursor_x`, `cursor_y` | Cursor position in the client area divided by `window_width` or `window_height`. Below `0` or above `1` when the cursor is outside the window. Uses the screen position when the window position is unknown. |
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

- Slots, such as `ps-t0`, which read the filter index of the bound texture: [filter index](../filters/filter-declaration.md#filter-index).
- Shader stages, such as `ps` and `ps->srv_type(0)`: [shader operands](shader-operands.md).
- Indexed IniParams, such as `x[row]`: [IniParams](ini-params.md).
- Resource members, such as `ResourceFoo->width`: [resource metadata](../resources/resource-metadata.md).
- Sound properties, such as `SoundFoo->volume` or `PoolFoo[$i]->volume`: [sounds](../sounds/README.md).
- Pool variables and filter values: [pool variables](../pools/variables.md) and [filters](../filters/texture-filtering.md).

## Example

```ini
[CommandListScale]
local $scale = window_width / res_width
x0 = $scale
```

This sets `x0` to the ratio of the window width to the game resolution width.
