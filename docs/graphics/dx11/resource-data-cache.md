# Resource Data Cache

The `cache_resource_data` key keeps a copy of selected buffers in RAM. `Store`, `->HashRegion()` and `->SpatialHash()` read that copy when one is held, which avoids a GPU readback.

## Setting

```ini
[Rendering]
cache_resource_data = constant_buffer
```

The value is a space-separated list of names. The default is `none`.

| Name | Buffers cached |
| --- | --- |
| `vertex_buffer` | Vertex buffers |
| `index_buffer` | Index buffers |
| `constant_buffer` | Constant buffers |
| `shader_resource` | Buffers that can be bound as shader resource views |
| `unordered_access` | Buffers that can be bound as unordered access views |
| `all` | All five types above |
| `none` | Nothing |

A buffer is cached when any of its bind flags is listed. An unknown name logs a warning.

A config reload that changes the cached set drops every copy.

## Copy Updates

* A game `Map` with `D3D11_MAP_WRITE_DISCARD` or `D3D11_MAP_READ_WRITE` is captured when the buffer is unmapped.
* A `D3D11_MAP_WRITE` or `D3D11_MAP_WRITE_NO_OVERWRITE` map is not captured: the copy keeps its earlier content.
* `CopySubresourceRegion` into a cached buffer writes the source's range into the destination's copy. When the source has no copy of that range, the destination's copy is dropped. A destination with no copy gets one only when the source's range covers the whole destination buffer.
* `CopyResource`, `CopySubresourceRegion1`, `CopyStructureCount`, `UpdateSubresource`, `UpdateSubresource1` and `DiscardResource` drop the copy and capture nothing.
* A GPU write drops the copy: a draw or dispatch with the buffer bound as a UAV, a draw with it bound as a stream output target, a render target view or UAV clear, `ClearView`, or the INI `Clear` command.

## Readers

### HashRegion and SpatialHash

[`->HashRegion()`](../../scripting/ini/resources/resource-metadata.md#hashregionbyte_offset-byte_size) and [`->SpatialHash()`](../../scripting/ini/resources/resource-metadata.md#spatialhashx-y-z-cell_size) require the buffer type to be cached, through `cache_resource_data` or [`track_region_hashes`](#track-region-hashes). For an uncached buffer, the value is `-1.0` (`UNKNOWN`).

For a cached pipeline buffer with no copy held, the first hash reads the whole buffer from the GPU, which stalls the pipeline, and keeps the copy.

A custom resource never triggers a readback. It is hashed from the copy its source held when it was assigned with `ref` or `copy`. A later `Map` or GPU write to the source does not change that value until the line runs again. `CopySubresourceRegion` into the source can change the shared bytes: `->SpatialHash()` and new `->HashRegion()` ranges see them, but a range already hashed keeps its old value. An assignment from a source with no copy drops the copy of the earlier assignment. A custom resource with no copy returns `-1.0`.

### Store

Caching is optional for [`Store`](../../scripting/ini/commands/README.md#store). With a copy held, it reads the value from RAM with no stall. Without one, it reads through a staging buffer and stalls. `Store` does not create a copy.

A custom resource assigned with `ref` is the game's buffer itself, so `Store` uses that buffer's copy. A `copy` custom resource is a separate buffer, and `Store` always reads it from the GPU.

## Track Region Hashes

```ini
[Rendering]
track_region_hashes = 1
```

The default is `0`. When it is `1`, the cached set also includes vertex and index buffers, and the types of every `->HashRegion()`, `->SpatialHash()` and `Store` target in the loaded INI files. A target that is not a `vb`, `ib`, `cb`, `t` or `u` slot, such as a custom resource, counts as every type.

The key also changes how vertex and index buffers are hashed for `[TextureOverride]` matching, see [`d3dx.ini`](../../../Dependencies/d3dx.ini).
