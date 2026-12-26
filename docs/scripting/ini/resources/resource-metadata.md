# Resource Metadata

Resource metadata can be accessed using two operators:

- `@` returns a numeric identity for the underlying D3D11 resource.
- `->` retrieves resource attributes such as size and stride.

## Resource Identity (`@`)

Returns a numeric (floating point) identity value for the underlying D3D11 resource.
* Can be used with any `ResourceCopyTarget` entity, such as `@ResourceCustom` or `@vs-t0`.
* Returns `0` if no underlying D3D11 resource is available.

```ini
$resource_id_custom = @ResourceFoo
$resource_id_d3d11 = @vs-t0
```

The identity value is derived from the **C++ pointer** to the underlying D3D11 resource. It has **nothing** to do with the resource data itself, so it is not a replacement for data hashes.

> It's essentially a 30-bit hash of 48-bit virtual memory address (standard x86-64 processors typically don't use upper 16 bits). This allows the value to fit into INI variables, which use IEEE-754 floats, where upper 7 bits become the exponent, and lower 23 bits become the mantissa.

### Non-null Resource Check

Resource identity provides an efficient way to check for non-null resource:

```ini
if @ResourceFoo
    ; Do something
endif
```

> It's a lightweight alternative to `ResourceFoo !== null`, which is significantly more expensive.

## Resource Attributes (`->`)

Resource attributes can be accessed using the `->` syntax.

### `BindFlags`

Returns [D3D11_BIND_FLAGs](../expressions/literals.md#d3d11_bind_flags-enum-literals) of a resource. For a custom resource that is not created yet, it returns the flags it will be created with.

```ini
$bind_flags = ResourceFoo->BindFlags
```

### `Offset`

Returns the byte offset of the currently configured buffer region. It also works on `t` and `u` slots, custom resources and pool elements. A resource that holds a whole buffer returns `0`.

For constant buffers, index buffers, and vertex buffers, the offset is derived from the binding and the draw call:

* Constant buffers - `FirstConstant` times 16
* Index buffers - the offset the buffer was bound at plus `FirstIndex` times the index size
* Vertex buffers - the offset the buffer was bound at plus `FirstVertex` times the stride

```ini
$offset = vs-cb0->Offset
$offset = ib->Offset
$offset = vb0->Offset
```

### `Size`

Returns the resource size in bytes. On a constant buffer slot this is the size of the bound region, on any other slot the size of the whole buffer. Textures return `-3`.

```ini
$size = ResourceFoo->Size
```

### `Stride`

Returns the resource stride in bytes. A constant buffer slot returns `16`. A custom resource returns its `stride` key if set, else the size of its `format`. Anything else returns the stride recorded with the resource, or `-1` for a buffer without one and `-3` for a texture.

```ini
$stride = ResourceFoo->Stride
```

### `Format`

Returns [DXGI_FORMAT](../expressions/literals.md#dxgi_format-enum-literals) of resource (integer enum value). A buffer without a format returns `-1`.

```ini
$format = ResourceFoo->Format
```

### `Array`

Returns the array dimension of **texture** resource. Buffers and 3D textures return `-4`.

`Array`, `Mips`, `Width` and `Height` describe the whole resource, not the mip, slice or range that the bound view exposes. A custom resource returns the `array`, `mips`, `width` or `height` key of its section as written, before `width_multiply` and `height_multiply`.

```ini
$array = ResourceTexture->Array
```

### `Mips`

Returns mipmap level count of **texture** resource. Buffers return `-4`.

```ini
$mips = ResourceTexture->Mips
```

### `Width`

Returns width of **texture** resource (in [texels](https://en.wikipedia.org/wiki/Texel_(graphics))). Buffers return `-4`.

```ini
$width = ResourceTexture->Width
```

### `Height`

Returns height of **texture** resource (in [texels](https://en.wikipedia.org/wiki/Texel_(graphics))). A 1D texture returns `1` and buffers return `-4`.

```ini
$height = ResourceTexture->Height
```

### `SourceStride`

Returns the stride of the resource that the target **custom** resource was copied or referenced from. For a typed buffer bound through a view, it is the size of the view's format. The target's own `stride` key does not change it. A source that is itself a custom resource passes on the source stride it recorded, so a chain of copies keeps the first one.

Returns `0` before the first assignment. Anything but a custom resource, and a pool element that was never assigned, returns `-1`.

```ini
[ResourceBar]
type = Buffer
stride = 42
filename = Bar.buf

[PoolFoo]
pool_size = 2
type = Buffer
format = R32_FLOAT

[CommandListReadStride]
PoolFoo[0] = copy ResourceBar

; Returns 42.
local $bar_stride = PoolFoo[0]->SourceStride
; Returns 4, the size of R32_FLOAT.
local $foo_stride = PoolFoo[0]->Stride
```

Pipeline slots, such as `vb0`, are not supported by `SourceStride`.

### `HashRegion($byte_offset, $byte_size)`

Returns a hash of the buffer contents in the specified region.

* `$byte_offset` - byte offset of the region, relative to the currently configured [buffer region](resource-regions.md) of the target.
* `$byte_size` - size of the region in bytes. A region past the end of the buffer is truncated.

For `cb`, `vb` and `ib` slots the offset starts at the value of [`->Offset`](#offset). For a custom resource it starts at the region the resource was assigned from. For `t` and `u` slots it starts at the beginning of the buffer, not of the view.

```ini
; Hash of the first 64 bytes visible to the shader.
$object_id = vs-cb1->HashRegion(0, 64)
```

The value is a CRC32C of the data encoded as a 30-bit float, so it fits an INI variable and can be compared or used as a [FIFO pool](../pools/indexing.md#fifo-indexing) key. It is derived from the data itself, unlike the [resource identity](#resource-identity-), so equal data in different buffers produces the same hash.

Hashing requires a CPU-side copy of the buffer contents, so the buffer type has to be listed in `cache_resource_data` in the `[Rendering]` section. Hashing a buffer of a type that is not cached returns an [error value](#error-values). A buffer of a cached type that has no CPU copy yet is read from the GPU, which stalls the GPU.

```ini
[Rendering]
; Any of vertex_buffer, index_buffer, constant_buffer, shader_resource and unordered_access, or all, or none.
cache_resource_data = constant_buffer
```

Cached data is captured when the game writes the buffer through a `Map` that discards or reads and writes, and a `CopySubresourceRegion` from a cached buffer carries its data over. `UpdateSubresource` and `CopyResource` drop the copy instead. The hash of a region is then computed once per data change. A pipeline buffer with no copy, such as one the GPU wrote, is read back when it is next hashed, which stalls the pipeline. [Resource Data Cache](../../../graphics/dx11/resource-data-cache.md#copy-updates) lists every case.

A buffer is cached when any of its bind flags is listed. `shader_resource` and `unordered_access` cover structured, raw and typed buffers bound as SRVs or UAVs, and `all` covers every type above. Textures are never cached: hashing one returns an [error value](#error-values).

The copy is dropped whenever the GPU may have written the buffer: a draw or dispatch with it bound as a UAV, a draw with it bound as a render target or a stream output target, a render target view or UAV clear, `ClearView`, the INI `Clear` command, `CopyStructureCount`, or a copy into it that brings no cached data. The next hash reads it back again. A write recorded on a deferred context drops the copy when it is recorded, and again each time its command list is executed. A `Map` with `WRITE` or `WRITE_NO_OVERWRITE` drops the copy too. After that, a region hash reads its region back once after each such write. `->SpatialHash()` reads back once per frame for the same offsets and cell size, and again after a write.

> `track_region_hashes = 1` adds the buffer types the loaded ini files hash or `Store` from to this list, so ini files that only set it keep working. A target that is not a `vb`, `ib`, `cb`, `t` or `u` slot (such as a custom resource) counts as every type, and vertex and index buffers are always included.

A custom resource can be hashed only after `ref` or `copy` assigned it from a buffer of a cached type. Other custom resources return an [error value](#error-values). If the source had no CPU copy at that time, the hash reads from the GPU. See [HashRegion and SpatialHash](../../../graphics/dx11/resource-data-cache.md#hashregion-and-spatialhash).

> **Experimental:** `->HashRegion(...)` is experimental and its behavior may change. **Only CB regions** are really tested.

### `SpatialHash($x, $y, $z, $cell_size)`

Returns a **spatial hash** of a world position stored in the buffer: the position is quantized into a 4096×256×4096 grid of cells (X, Y, Z) and the cell coordinates are packed into a single value.

* `$x`, `$y`, `$z` - offsets of the three position floats, in 32-bit elements, relative to the currently configured [buffer region](resource-regions.md) of the target.
* `$cell_size` - size of a grid cell in world units.

```ini
; Position at floats 12-14 of the visible region, 0.5 unit cells.
$hash = vs-cb1->SpatialHash(12, 13, 14, 0.5)
```

Positions within the same cell produce the same hash, and positions in neighboring cells produce hashes that a [spatial pool](../pools/indexing.md#spatial-indexing) can resolve to the same element. The grid wraps around along each axis, so positions `4096` cells apart on X or Z (`256` on Y) collide. A few distant cells share a hash.

The offsets start at the same place as for [`HashRegion`](#hashregionbyte_offset-byte_size), and the same data caching rules apply.

> **Experimental:** `->SpatialHash(...)` is experimental and its behavior may change. **Only CB regions** are really tested.

### `HammingDistance(FilterReferenceTexture)`

Returns the [Hamming distance](../filters/texture-filtering-advanced.md#2-what-is-hamming-distance) between the dHash of the target texture and `match_dhash` of [FilterTexture](../filters/README.md).

```ini
[FilterReferenceTexture]
match_dhash = 56577a2d6a2759a8

[CommandListMeasure]
local $hamming_distance = ps-t0->HammingDistance(FilterReferenceTexture)
```

- `0` means an exact dHash match.
- Larger values indicate greater differences.
- `64` represents the maximum possible Hamming distance.

An empty slot returns `-2`. A texture whose dHash cannot be calculated returns `-1`.

### `Match(Expression)`

Returns `1` when the resource in the slot satisfies the expression and `0` otherwise, including when the slot is empty. The expression joins [Filter](../filters/README.md) names and texture hashes with `~ & ^ |` and parentheses.

```ini
if ps-t0->Match((FilterEyes | cafe86c8) & ~FilterHidden)
    ; ps-t0 matches.
endif
```

See [Slot Match](../filters/slot-match.md) for the operands, the operators and the slots it works on.

### Members Described Elsewhere

| Member | Page |
| ------ | ---- |
| `->Index`, `->LastFrame`, `PoolFoo->Size` | [Pool Metadata](../pools/pool-metadata.md) |
| `->ElementFormat`, `->ElementOffset` | [Input Layouts](../input-layouts/README.md) |
| `->Region` | [Resource Regions](resource-regions.md) |

### Performance

Description attributes such as `->Width`, `->Size` and `->Format` never read data from the GPU.

A custom resource answers from its own stored values when it has them: the keys of its section, such as `width`, and the size of a buffer.

```ini
ResourceFoo->Size
```

For a pipeline slot, or a custom resource without a stored value, the DLL queries the D3D11 resource.

```ini
vb0->Size
```

The DLL keeps the answer while the command list runs, until a binding changes, so reading several attributes of `vb0` queries it once. A slot whose index is an expression or a filter, such as `ps-t[$i]`, is queried on every read.

These members can read data back from the GPU, which stalls it:

* [`->HashRegion`](#hashregionbyte_offset-byte_size) and `->SpatialHash` read back only when the buffer has no CPU copy.
* `->HammingDistance`, and `->Match` with a filter that sets `match_dhash`, compute the dHash on the GPU and read it back once. The result is [cached](../filters/texture-filtering-advanced.md#computation-and-performance) until the game writes to the texture.

### Error Values

Attribute getters return the following values when data retrieval fails:

| Value   | Meaning                                                   |
| ------- | --------------------------------------------------------- |
| `-1.0f` | `UNKNOWN` - all data sources returned `0`                 |
| `-2.0f` | `RESOURCE_NOT_FOUND` - the slot is empty or no resource was assigned. `->BindFlags` and `->Match` return `0` instead |
| `-3.0f` | `NOT_A_BUFFER` - the target is not a D3D11 buffer         |
| `-4.0f` | `NOT_A_TEXTURE` - the target is not a texture resource    |
