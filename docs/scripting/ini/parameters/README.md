# INI Runtime Parameters

INI expressions can read runtime parameters. `DRAW_NUMBER` and `DISPATCH_NUMBER` change with every call. The others on this page are updated once per frame at `Present` and keep their value until the next one.

## `FRAME_NUMBER`

Returns the number of the current frame.

```ini
$frame_id = FRAME_NUMBER
```

The frame boundary is defined by the `Present` call.

## `DRAW_NUMBER`

Returns the number of the current draw call within the frame.

```ini
$draw_id = DRAW_NUMBER
```

The counter starts at `1` for each new frame. On a deferred context it also starts again after each finished command list. Draws that INI command lists issue are not counted. The pre list of `[Present]` reads the total of the frame, and the post list reads `0`.

## `DISPATCH_NUMBER`

Returns the number of the current compute dispatch within the frame.

```ini
$dispatch_id = DISPATCH_NUMBER
```

The counter starts at `1` for each new frame. On a deferred context it also starts again after each finished command list. Dispatches that INI command lists issue are not counted. The pre list of `[Present]` reads the total of the frame, and the post list reads `0`.

## `TIME`

Returns the number of seconds since the DLL was loaded, updated once per frame. The value is a 32-bit float, so its step grows with time: about 0.24 ms after one hour and 2 ms after five hours. For exact steps between frames, use [`FRAME_TIME`](#frame_time).

```ini
$run_time = TIME
```

## `FRAME_TIME`

Returns a number of seconds passed between the previous and the current frame. Has microsecond precision. It is `0` in the first frame, and it can also be used in `condition` of `[Key]` and `[Preset]`.

```ini
$frame_time = FRAME_TIME
```

## `FPS`

Returns average FPS calculated by exponential moving average based counter. Works only in command lists, not in `condition` of `[Key]` and `[Preset]`.

```ini
$fps = FPS
```

The other runtime operands, such as `RES_WIDTH`, `VERTEX_COUNT`, `RT_WIDTH` and the cursor position, are listed in [operands](../expressions/operands.md).
