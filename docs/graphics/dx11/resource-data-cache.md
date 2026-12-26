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

A buffer is cached when any of its bind flags is listed. An unknown name logs a warning. `none` works only on its own; in a list it counts as an unknown name.

A config reload that changes the cached set drops every copy.

## Copy Updates

* A game `Map` with `D3D11_MAP_WRITE_DISCARD` or `D3D11_MAP_READ_WRITE` is captured when the buffer is unmapped.
* A `D3D11_MAP_WRITE` or `D3D11_MAP_WRITE_NO_OVERWRITE` map is not captured: the copy is dropped when the buffer is unmapped. See [HashRegion and SpatialHash](#hashregion-and-spatialhash) for how the buffer is hashed after that.
* `CopySubresourceRegion` into a cached buffer writes the source's range into the destination's copy. When the source has no copy of that range, the destination's copy is dropped. A destination with no copy gets one only when the source's range covers the whole destination buffer.
* `CopyResource`, `CopySubresourceRegion1`, `CopyStructureCount`, `UpdateSubresource`, `UpdateSubresource1` and `DiscardResource` drop the copy and capture nothing.
* A GPU write drops the copy: a draw or dispatch with the buffer bound as a UAV, a draw with it bound as a render target or a stream output target, a render target view or UAV clear, `ClearView`, or the INI `Clear` command.
* A write recorded on a deferred context drops the copy when it is recorded, and again each time its command list is executed.

## Readers

### HashRegion and SpatialHash

[`->HashRegion()`](../../scripting/ini/resources/resource-metadata.md#hashregionbyte_offset-byte_size) and [`->SpatialHash()`](../../scripting/ini/resources/resource-metadata.md#spatialhashx-y-z-cell_size) require the buffer type to be cached, through `cache_resource_data` or [`track_region_hashes`](#track-region-hashes). For an uncached buffer, or when the hash is `0`, the value is `-1.0` (`UNKNOWN`).

For a cached pipeline buffer with no copy held, the first hash reads the whole buffer from the GPU, which stalls the pipeline, and keeps the copy.

After a `D3D11_MAP_WRITE` or `D3D11_MAP_WRITE_NO_OVERWRITE` map this changes until the next captured write: a hash reads back only the bytes it hashes and keeps the hash, not a copy. `->SpatialHash()` reads back at most once per frame for the same offsets and cell size, and again after a write. A constant buffer is read back whole, and a structured buffer by whole elements.

A custom resource is hashed from the copy its source held when it was assigned with `ref` or `copy`. A later `Map` or GPU write to the source does not change that value until the line runs again. `CopySubresourceRegion` into the source can change the shared bytes: `->SpatialHash()` and new `->HashRegion()` ranges see them, but a range already hashed keeps its old value. If the source held no copy but is of a cached type, the hash reads from the GPU: through `ref` it behaves as for the source buffer itself, and a `copy` is read back on every hash. Otherwise, and for a custom resource never assigned from a buffer, the value is `-1.0`.

### Store

Caching is optional for [`Store`](../../scripting/ini/commands/state.md#store). With a copy held, it reads the value from RAM with no stall. Without one, it reads through a staging buffer and stalls. On a deferred context it cannot read from the GPU, so without a copy it stores `0` and warns once per line. `Store` does not create a copy. [`store_async`](../../scripting/ini/commands/state.md#store_async) always reads from the GPU.

A custom resource assigned with `ref` is the game's buffer itself, so `Store` uses that buffer's copy. A `copy` custom resource is a separate buffer, and `Store` always reads it from the GPU.

## Track Region Hashes

```ini
[Rendering]
track_region_hashes = 1
```

The default is `0`. When it is `1`, the cached set also includes vertex and index buffers, and the types of every `->HashRegion()`, `->SpatialHash()` and `Store` target in the loaded INI files. A target that is not a `vb`, `ib`, `cb`, `t` or `u` slot, such as a custom resource, counts as every type.

The key also changes how vertex and index buffers are hashed for `[TextureOverride]` matching, see [`d3dx.ini`](../../../Dependencies/d3dx.ini). A `hash` section then matches such a buffer only if it also sets `match_index_count` (indexed draws) or `match_vertex_count` (other draws) to exact values, see [TextureOverride](../../scripting/ini/sections/texture-override.md#matching).
