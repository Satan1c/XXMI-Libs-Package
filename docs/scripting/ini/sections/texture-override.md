# TextureOverride

Matches a texture or buffer and changes it: its format, its size, or the size of a buffer. It can also run command lists, which can [skip the game's draw call](../commands/handling.md).

## Matching

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `hash` | Hexadecimal, 8 digits | None | Texture hash to match. A longer value logs a warning, and only the last 8 digits are used. A bad value logs `Hash parse error` and counts as missing. |
| `match_priority` | Integer | 0 | Order of sections that match the same hash (see below). |
| `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count`, `match_instance_count` | Numeric expression | None | Matches the draw call that uses the resource. |
| `match_type`, `match_usage`, `match_bind_flags`, `match_cpu_access_flags`, `match_misc_flags`, `match_byte_width`, `match_stride`, `match_mips`, `match_format`, `match_width`, `match_height`, `match_depth`, `match_array`, `match_msaa`, `match_msaa_quality` | Value or list | None, except `match_usage` | Matches the resource description. See the rules below the table. |

Numeric keys (`match_byte_width`, `match_stride`, `match_mips`, `match_width`, `match_height`, `match_depth`, `match_array`, `match_msaa`, `match_msaa_quality`) and the draw call keys take an operator and a value:

- Operators: `<=`, `>=`, `<`, `>`, `=` and `!` (not equal). Without an operator, `=` is used.
- Values: an integer. The resource keys also accept a field name (`width`, `height`, `depth`, `array`, `res_width` or `res_height`), which may be multiplied by a second field, and then by `* n` and `/ n`. An example is `match_byte_width = res_width * res_height * 4`.

A numeric key also takes a list. `|` separates alternatives, `&` separates terms that must all match, and `low:high` is a range.

`match_type`, `match_usage` and `match_format` take a name or a `|` list of names. A `!` in front of a name excludes it. The names are listed in [Match Option Syntax](../filters/match-syntax.md#names).

`match_bind_flags`, `match_cpu_access_flags` and `match_misc_flags` take flag names. See [Flags](../filters/match-syntax.md#flags).

In a section with match keys, `match_usage` defaults to `default`. Set it to match a resource with another usage.

A section uses either `hash` or the resource match keys of the last table row. A section with both uses `hash` and logs `Cannot use hash= and match options together!`. The draw call keys can be added to either kind. A section with neither `hash` nor a resource match key logs `Section missing Hash= or valid match options` and is skipped, even if it has draw call keys.

At resource creation, a hash match hides the match-key sections for that resource. The match-key sections apply only when no hash section matches. `CheckTextureOverride` uses both kinds: matching hash sections run first, then matching match-key sections, whatever their priorities are.

A section with a draw call key, such as `match_index_count`, never matches at resource creation, because there is no draw call yet. Its buffer size still counts for the other sections with the same hash, see [Buffer resizing](#buffer-resizing).

With [`track_region_hashes`](../../../graphics/dx11/resource-data-cache.md#track-region-hashes) on, a `hash` section matches a vertex or index buffer only if it also sets `match_index_count` (indexed draws) or `match_vertex_count` (other draws) to exact values. `hash` is then the region hash that the hunting overlay shows.

## Order

Sections that match the same hash, and match-key sections among themselves, are sorted by `match_priority`, lowest first. Sections with equal priority are sorted by section name.

- Resize keys apply in that order, each to the result of the sections before it. A later `Width` or `Height` replaces the earlier value, and a later multiply acts on the size the earlier sections set.
- Command lists run in that order too. The highest priority section runs last.
- `deny_cpu_read` and `expand_region_copy` apply when any matching section sets them to `true`, matched by `hash` or by match options. The draw call keys are not checked for these two keys.

Two sections with the same `hash` log a `Possible Mod Conflict` warning, unless one of them has a draw call key or `match_priority`. Both still apply.

## Filter index

`filter_index` takes a number and is not set by default. A slot such as `ps-t0` in a condition reads it. See [Filter Index](../filters/filter-declaration.md#filter-index).

## Changing the texture

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `Format` | DXGI format number | -1 (not set) | Format the texture is created with. 2D and 3D textures only. |
| `Width`, `Height` | Integer | -1 (not set) | Size the texture is created with. 2D and 3D textures only. |
| `width_multiply`, `height_multiply` | Float | 1.0 | Multiplies the width or height after `Width` or `Height` is applied. The result is truncated to an integer. 1.0 leaves it unchanged. 2D and 3D textures only. |
| `deny_cpu_read` | `true`, `false` | `false` | When the game maps the first subresource with `D3D11_MAP_READ`, it gets a substitute buffer with undefined contents instead of the real data. Applies when any matching section sets it. |
| `expand_region_copy` | `true`, `false` | `false` | Widens copies into the texture to its full width. See [Resource Declaration](../resources/resource-declaration.md#uav_byte_stride-and-expand_region_copy). Applies when any matching section sets it. |
| `Iteration` | Up to 10 positive integers, comma-separated | None | Applies the format and size keys, `override_vertex_count` included, only to these matching resource creations, counted from 1 since the config was loaded. `Iteration = 1, 2` changes the first two. Command lines and the other keys are not affected. |

1D textures are not changed by any key in this table.

In a section with draw call match keys, `Format`, `Width`, `Height`, `width_multiply` and `height_multiply` do nothing, with a warning.

## Buffer resizing

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `override_vertex_count` | Integer above 0 | -1 (not set) | Vertex count of the buffer. Needs `override_byte_stride`. Without it the buffer keeps its size and an error is shown; the rest of the section still works. |
| `override_byte_stride` | Integer above 0 | -1 (not set) | Bytes per vertex. |
| `uav_byte_stride` | Integer above 0 | -1 (not set) | Stride used for the element count of a UAV. Needs `override_vertex_count` and `override_byte_stride`. |

The buffer size is `override_byte_stride` times `override_vertex_count`. A buffer that is already larger is left unchanged. If the product does not fit in 32 bits, the buffer keeps its size and an error is shown; the rest of the section still works. When several sections with the same hash set a buffer size, the largest one is used for all of them. Without `uav_byte_stride`, the element count is the vertex count. With it, the element count is the buffer size divided by the stride. A view that does not start at element 0 gets the elements from its start to the end of the buffer. The element count changes only if the override enlarged the buffer.

A section whose name or namespace contains `VertexLimitRaise`, in any letter case, gets a buffer size of 8800000 bytes when it does not set `override_vertex_count`. See [Buffer Resizing](../resources/buffer-resizing.md).

## Example

Minimal:

```ini
[TextureOverrideDiffuse]
hash = 5f0a3c21
```

Realistic: a vertex buffer that is raised to 65536 vertices of 44 bytes each.

```ini
[TextureOverrideVertexBuffer]
hash = 1234abcd
override_vertex_count = 65536
override_byte_stride = 44
```

The buffer is 65536 x 44 = 2883584 bytes. Without `uav_byte_stride`, its element count is 65536.
