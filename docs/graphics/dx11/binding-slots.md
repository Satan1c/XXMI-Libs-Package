# Binding Slots

A slot is the number that a shader stage or the output merger uses to read or write a resource.
The INI syntax for each slot type is in [slot indexing](../../scripting/ini/resources/slot-indexing.md).
This page lists the slot numbers the INI accepts and the limits that Direct3D 11 sets.

## INI slot ranges

| Slot | Syntax | Valid numbers |
|------|--------|---------------|
| Render target | `o` | 0 to 7 |
| Vertex buffer | `vb` | 0 to 31 |
| Stream output | `so` | 0 to 3 |
| Shader resource | `<stage>-t` | 0 to 127 |
| Constant buffer | `<stage>-cb` | 0 to 13 |
| Unordered access view | `<stage>-u` | 0 to 63, for `ps` and `cs` only |

`<stage>` is one of `vs`, `hs`, `ds`, `gs`, `ps` or `cs`.
The depth target `od` has no number.

A slot number outside its range is not accepted.

```ini
ps-t127 = ref ResourceLast   ; last shader resource slot
ps-t[0:3] = ref ResourceFoo  ; slots t0 to t3 with the same resource
```

## D3D11 UAV limits

Direct3D 11 limits UAV slots by runtime and device:

- Direct3D 11.0: 8 UAV slots, shared with render targets in the output merger.
- Direct3D 11.1 with hardware support: 64 UAV slots for the compute stage and 64 for the output merger.

Vertex and geometry shader UAVs need the Direct3D 11.1 runtime and hardware support.
The INI does not accept them, since `<stage>-u` is valid only for `ps` and `cs`.

## Shared output range

Render targets and pixel shader UAVs use the same output merger slots.
A `ps-u` bind calls [OMSetRenderTargetsAndUnorderedAccessViews](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-omsetrendertargetsandunorderedaccessviews) with `D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL`.
So `ps-uN` unbinds every render target in slot N and above.
With `o0` and `o1` bound, the first free UAV slot is `u2`, and `ps-u0` unbinds both render targets.

- `oN` replaces only that render target and keeps the others.
- Setting render targets while keeping UAVs unbinds UAVs in slots below the new render target count.
  So set the render targets first, then bind UAVs at or above the render target count.

## Input after output

If a buffer is bound for writing (as a UAV, render target or stream output target) and then bound as an input, the write slot that held it is set to NULL.

## Stream output

The `so` slots receive output from the last shader stage before the rasterizer: vertex, domain or geometry.
See [stream output](../../scripting/ini/resources/stream-output.md) for the capture steps and the limits.
