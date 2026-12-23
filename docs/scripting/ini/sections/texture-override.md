# TextureOverride

Matches a texture or buffer and changes it: its format, its size, or the size of a buffer. It can also run command lists, which can [skip the game's draw call](../commands/handling.md).

## Matching

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `hash` | Hexadecimal hash | None | Texture hash to match. |
| `match_priority` | Integer | 0 | Order of sections that match the same hash (see below). |
| `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count`, `match_instance_count` | Numeric expression | None | Matches the draw call that uses the resource. |
| `match_type`, `match_usage`, `match_bind_flags`, `match_cpu_access_flags`, `match_misc_flags`, `match_byte_width`, `match_stride`, `match_mips`, `match_format`, `match_width`, `match_height`, `match_depth`, `match_array`, `match_msaa`, `match_msaa_quality` | Value or list | None, except `match_usage` | Matches the resource description. See the rules below the table. |

Numeric keys (`match_byte_width`, `match_stride`, `match_mips`, `match_width`, `match_height`, `match_depth`, `match_array`, `match_msaa`, `match_msaa_quality`) and the draw call keys take an operator and a value:

- Operators: `<=`, `>=`, `<`, `>`, `=` and `!` (not equal). Without an operator, `=` is used.
- Values: an integer. The resource keys also accept a field name (`width`, `height`, `depth`, `array`, `res_width` or `res_height`), which may be multiplied by a second field, and then by `* n` and `/ n`. An example is `match_byte_width = res_width * res_height * 4`.

A numeric key also takes a list. `|` separates alternatives, `&` separates terms that must all match, and `low:high` is a range.

`match_type`, `match_usage` and `match_format` take a name or a `|` list of names. A `!` in front of a name excludes it. The names are listed in [Match Option Syntax](../filters/match-syntax.md#names).

In a section with match keys, `match_usage` defaults to `default`. Set it to match a resource with another usage.

A section uses either `hash` or the match keys. A section with both uses `hash` and logs `Cannot use hash= and match options together!`. A section with neither is skipped.

At resource creation, a hash match hides the match-key sections for that resource. The match-key sections apply only when no hash section matches.

## Order

Sections that match the same hash are sorted by `match_priority`, lowest first. Sections with equal priority are sorted by section name.

- Resize keys apply in that order, each to the result of the sections before it. A later `Width` or `Height` replaces the earlier value, and a later multiply acts on the size the earlier sections set.
- Command lists run in that order too. The highest priority section runs last.
- `deny_cpu_read` and `expand_region_copy` are read from the first section in that order only. Other sections' values for these keys are ignored. `expand_region_copy` applies to hash matches only.

## Filter index

`filter_index` takes a number and is not set by default. A slot such as `ps-t0` in a condition reads it. See [Filter Index](../filters/filter-declaration.md#filter-index).

## Replacing the texture

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `Format` | DXGI format number | -1 (not set) | Format of the replacement texture. 2D and 3D textures only. |
| `Width`, `Height` | Integer | -1 (not set) | Size of the replacement texture. 2D and 3D textures only. |
| `width_multiply`, `height_multiply` | Float | 1.0 | Multiplies the width or height after `Width` or `Height` is applied. The result is truncated to an integer. 1.0 leaves it unchanged. 2D and 3D textures only. |
| `deny_cpu_read` | `true`, `false` | `false` | When the game maps the first subresource with `D3D11_MAP_READ`, it gets a substitute buffer with undefined contents instead of the real data. Value taken from the first section in Order (see above). |
| `expand_region_copy` | `true`, `false` | `false` | Widens copies into the texture to its full width. See [Resource Declaration](../resources/resource-declaration.md#uav_byte_stride-and-expand_region_copy). Value taken from the first section in Order (see above). |
| `Iteration` | Up to 10 positive integers, comma-separated | None | Iterations the section applies to. The list always starts with 0, so `Iteration = 1, 2` also matches 0. |

1D textures are not changed by any key in this table.

## Buffer resizing

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `override_vertex_count` | Integer above 0 | -1 (not set) | Vertex count of the buffer. Needs `override_byte_stride`, or the section is skipped with an error. |
| `override_byte_stride` | Integer above 0 | -1 (not set) | Bytes per vertex. |
| `uav_byte_stride` | Integer above 0 | -1 (not set) | Stride used for the element count of a UAV. |

The buffer size is `override_byte_stride` times `override_vertex_count`. A buffer that is already larger is left unchanged. The section is skipped with an error if the product overflows. Without `uav_byte_stride`, the element count is the vertex count. With it, the element count is the buffer size divided by the stride.

A section whose name contains `VertexLimitRaise` gets a buffer size of 8800000 bytes when it does not set `override_vertex_count`. See [Buffer Resizing](../resources/buffer-resizing.md).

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
