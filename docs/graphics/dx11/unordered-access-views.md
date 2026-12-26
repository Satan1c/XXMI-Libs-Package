# Unordered Access Views

An unordered access view (UAV) lets a pixel or compute shader read and write a resource in the same pass.
In INI, a UAV is a custom resource with the `unordered_access` bind flag, bound to a `u` slot.
A resource bound with `ref` to a `u` slot gets the flag without the key.

## Declaring the resource

```ini
[ResourceCounter]
type = Buffer
format = R32_UINT
array = 1
bind_flags = unordered_access
```

A buffer needs a size, or it cannot be created. Here `array` gives one element of the 4-byte `format`.
The size can also come from `byte_width`, from `array` with `stride`, or from `data` or `filename`.

A buffer with `unordered_access` cannot also be a constant or stream output buffer. Vertex, index and shader resource use is allowed.
A structured buffer can only be a shader resource or a UAV.

For the other resource keys, see the [resource reference](../../scripting/ini/resources/README.md).

## Binding

Bind the resource to a compute shader slot with `ref`:

```ini
cs-u0 = ref ResourceCounter
cs-u[0:3] = ref PoolAppendBuffers[0:3]
```

Binding a `u` slot in a pixel shader follows the [shared output range](binding-slots.md#shared-output-range) rule.
A compute shader bind calls [CSSetUnorderedAccessViews](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/nf-d3d11-id3d11devicecontext-cssetunorderedaccessviews).

The INI accepts `ps-u` and `cs-u` slots 0 to 63. See [D3D11 UAV limits](binding-slots.md#d3d11-uav-limits) for the device limits.

## Counter

An append or consume buffer has a hidden counter.
D3D11 uses the counter only for a view created with the append or counter flag.
The fork creates only raw or plain buffer views, so `uav_counter` reaches only a view the game created that this resource holds.

`uav_counter` sets the count each time the resource is bound to a UAV slot: `-1` keeps the current count, `0` or more sets it, and other negative values are rejected.
See [uav_counter](../../scripting/ini/resources/resource-options.md#uav_counter).

## Byte stride

`uav_byte_stride` in a `[TextureOverride]` section sets the element count of the UAV that the game makes for an overridden buffer. The DLL raises the count only when the override made the buffer larger, and never lowers it.
The element count is `override_vertex_count * override_byte_stride` divided by the stride, less the first element of the view. See [uav_byte_stride](../../scripting/ini/resources/buffer-resizing.md#uav_byte_stride).

```ini
[TextureOverrideSkinning]
hash = 01234567
override_vertex_count = 100000
override_byte_stride = 16
uav_byte_stride = 16
```

With these values the buffer holds 100000 * 16 bytes and the UAV has 100000 elements.
Without a positive `uav_byte_stride`, the element count is `override_vertex_count`.

## Expanding region copies

`expand_region_copy` in a `[TextureOverride]` section widens copies into the matching texture.
It is off by default.

```ini
[TextureOverrideRefraction]
hash = 01234567
expand_region_copy = 1
```

When the game copies a region into this texture, the DLL widens the copy. Both textures must be 2D:

- The copy starts at x = 0 in the destination.
- The source box spans the full width of the destination.

The height and the vertical position are not changed. A copy without a source box is not changed.
