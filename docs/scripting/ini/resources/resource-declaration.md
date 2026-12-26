# Resource Declaration

A `[Resource*]` section declares a custom resource. Command lists bind it by name, in the same way they bind a resource from another section.

These are all the keys a `[Resource*]` section reads. [Resource Options](resource-options.md) describes `max_copies_per_frame`, `color_space` and `uav_counter` in more detail.

## Keys

| Key | Default | Meaning |
| --- | --- | --- |
| `type` | not set | The resource type. See [Types](#types). |
| `format` | not set | A DXGI format name, such as `R32_FLOAT`, in any case and with or without the `DXGI_FORMAT_` prefix, or its number. An unknown name logs a warning. |
| `filename` | not set | The file to load. See [Files](#files). |
| `data` | not set | Initial contents for a buffer. See [Initial Data](#initial-data). |
| `bind_flags` | not set | Bind flags to set on the resource, instead of the automatic ones. See [Bind Flags](#bind-flags). |
| `misc_flags` | not set | Miscellaneous flags to set on the resource. See [Misc Flags](#misc-flags). |
| `width`, `height`, `depth` | `-1` | Size in texels. |
| `mips`, `array` | `-1` | Mip level and array slice counts. |
| `msaa`, `msaa_quality` | `-1` | Multisample count and quality. |
| `byte_width` | `-1` | Size of a buffer in bytes. |
| `stride` | `-1` | Element stride of a buffer in bytes. |
| `width_multiply`, `height_multiply` | `1.0` | Scale factors applied to the width and height. |
| `color_space` | `DEFAULT` | See [Resource Options](resource-options.md). |
| `max_copies_per_frame` | `0` | See [Resource Options](resource-options.md). |
| `uav_counter` | `-1` | See [Resource Options](resource-options.md). |

`-1` keeps the value of the source when a `copy` line creates the resource. A resource that the section creates alone starts from zeros, so an unset value is 0, except `array` and `msaa` of a texture, which default to 1.

```ini
[ResourceLightColors]
type = StructuredBuffer
stride = 16
data = R32G32B32A32_FLOAT 1.0 0.0 0.0 1.0 0.0 1.0 0.0 1.0
```

## Format

`format` sets the DXGI format of the resource, and it applies without `data`. For a buffer with `stride` unset, the element size is the size of the format, so `format = R32_FLOAT` gives a stride of 4.

## Types

| Value | Resource |
| --- | --- |
| `Buffer`, `RWBuffer` | Typed buffer |
| `StructuredBuffer`, `RWStructuredBuffer`, `AppendStructuredBuffer`, `ConsumeStructuredBuffer` | Structured buffer |
| `ByteAddressBuffer`, `RWByteAddressBuffer` | Raw buffer |
| `Texture1D`, `RWTexture1D` | 1D texture |
| `Texture2D`, `RWTexture2D` | 2D texture |
| `Texture3D`, `RWTexture3D` | 3D texture |
| `TextureCube` | Cube texture. `array` is the number of cubes, 6 faces each. |

The `RW`, `Append` and `Consume` forms select the same resource as their base name.

```ini
[ResourceCounter]
type = RWStructuredBuffer
stride = 4
byte_width = 64
bind_flags = unordered_access
```

Buffers use `byte_width` and `stride`. Without `byte_width`, `array` is the number of elements and the size is `stride * array`. Textures use `width`, `height`, `depth`, `mips` and `array`.

## Files

`filename` loads the resource from a file. A relative name is looked up next to the `.ini` file that declares the section first. If the file is not there, it is looked up next to the DLL.

```ini
[ResourceBodyTexture]
type = Texture2D
filename = textures\body.dds
```

With a buffer `type` the file is read as raw bytes. Without one it is loaded as a texture: `.dds` files as DDS, all others as an image format Windows can decode, such as PNG or JPEG. For a texture file the size, format, mips, array, msaa and multiply keys are ignored, and only `bind_flags`, `misc_flags` and `color_space` apply. A file that fails to load shows a warning and the resource stays empty.

[Sound](../sounds/README.md) sections resolve `filename` the same way.

`filename` and `data` cannot be used together. The section logs a warning and the data is ignored.

## Initial Data

`data` sets the initial contents of a buffer. It is parsed when the section is loaded, and the buffer is created when a command first uses it. It is only read for `Buffer`, `StructuredBuffer` and `ByteAddressBuffer` types. A `data` line on a texture, or in a section without `type`, logs a warning and is ignored.

The buffer is as large as the data or the file. A larger `byte_width` pads it with zeros and a smaller one cuts it. A buffer with a size and no data is filled with zeros. A structured buffer with neither `stride` nor `format` is a single structure of the size of the data.

A quoted string is copied into the buffer one byte per character:

```ini
[ResourceLabel]
type = Buffer
data = "hello"
```

A character that does not fit in one byte is written as `?`.

Any other value is a list of numbers. If the first word is a format name, it sets the format of the numbers, and the rest are the values. For `type = Buffer` without `format` and `stride`, it is also the format of the buffer. Otherwise the numbers use `format`:

```ini
[ResourceIndices]
type = Buffer
data = R32_UINT 0 1 2 2 3 0
```

Separate the numbers with spaces. Without `format` and without a format name in `data`, the line logs `Unsupported format` and no data is used. A word that is not a number is skipped with a warning. `UNORM` takes values from 0 to 1 and `SNORM` from -1 to 1, and values outside are clamped with a warning.

The number formats are:

- 32-bit `FLOAT`, `UINT` and `SINT`, and `D32_FLOAT`.
- 16-bit `UNORM`, `SNORM`, `UINT` and `SINT`, and `D16_UNORM`.
- 8-bit `UNORM`, `SNORM`, `UINT` and `SINT`, including the sRGB formats, `B8G8R8A8`, `A8`, `R8G8_B8G8_UNORM` and `G8R8_G8B8_UNORM`.

Other formats, such as 16-bit float, `B8G8R8X8`, packed and compressed formats, log an `Unsupported format` warning. A quoted string needs `R8_UINT`, `R8_SINT` or no format. A number with a `0x` prefix gives the raw bits of the channel, for every format. A decimal value is still normalised for `UNORM` and `SNORM` formats and clamped. A hex value wider than the channel is cut to the channel width, and `UNORM` and `SNORM` formats also give a warning.

## Bind Flags

`bind_flags` takes one or more of these names, separated by spaces:

- `vertex_buffer`, `index_buffer`, `constant_buffer`
- `shader_resource`, `stream_output`
- `render_target`, `depth_stencil`, `unordered_access`
- `decoder`, `video_encoder`

Without this key, the DLL picks the flags from how the resource is used. The key replaces those flags, so list every use.

## Misc Flags

`misc_flags` takes one or more miscellaneous flag names, separated by spaces. The names are the D3D11 flags in lower case, without their prefix:

- `generate_mips`, `texturecube`, `resource_clamp`, `gdi_compatible`
- `drawindirect_args`, `buffer_allow_raw_views`, `buffer_structured`
- `shared`, `shared_keyedmutex`, `shared_nthandle`
- `restricted_content`, `restrict_shared_resource`, `restrict_shared_resource_driver`, `guarded`, `hw_protected`
- `tile_pool`, `tiled`

The flag that `type` needs is added where D3D11 accepts it together with these flags, so a `TextureCube` with `misc_flags = generate_mips` is still a cube. Where it does not, as for a `StructuredBuffer` with `drawindirect_args`, `misc_flags` wins.

```ini
; Arguments for an indirect draw, written by a compute shader.
[ResourceDrawArgs]
type = RWByteAddressBuffer
byte_width = 20
bind_flags = unordered_access
misc_flags = drawindirect_args buffer_allow_raw_views
```

## UAV Keys

### `uav_counter`

Sets the hidden counter of an append or consume buffer when the resource is bound to a UAV slot. The default is `-1`.

| Value | Effect |
| ----- | ------ |
| `-1` | Leave the counter as it is. |
| `0` or more | Set the counter to this value on bind. |
| Any other negative value | Rejected, with a warning. |

D3D11 uses the count only for views created with `D3D11_BUFFER_UAV_FLAG_APPEND` or `D3D11_BUFFER_UAV_FLAG_COUNTER`, and ignores it for other views. The fork never creates such a view, so the key only applies to a view the game created that this resource holds, such as one captured with `ResourceFoo = ref cs-u0`.

See [Resource Options](resource-options.md#uav_counter) for how the value reaches the bind.

### `uav_byte_stride` and `expand_region_copy`

These are `[TextureOverride]` keys, not `[Resource]` keys. `uav_byte_stride` is described in [Buffer Resizing](buffer-resizing.md). `expand_region_copy` is set on the `[TextureOverride]` of the destination texture to copy the full width of the destination.

```ini
[TextureOverrideRefraction]
hash = 12345678
; Widen copies into this texture to its full width.
expand_region_copy = 1
```

The section matches the destination texture by `hash` or by match options. When several sections match, one with `expand_region_copy = 1` is enough. Only `CopySubresourceRegion` calls that pass a source box are widened. A copy into that texture starts at x = 0 and spans the full width of the texture. The rows stay as the game set them. Both the source and the destination must be 2D textures.

