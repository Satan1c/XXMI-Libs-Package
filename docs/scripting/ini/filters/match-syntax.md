# Match Option Syntax

The `match_` options of `[TextureOverride]` and `[Filter]` sections share one value syntax. Each option takes one value, or a list joined by `|`. Ranges use `:` and exclusions use `!`. A single value works as before, so existing sections keep their meaning.

## Numbers

This applies to `match_width`, `match_height`, `match_depth`, `match_mips`, `match_array`, `match_byte_width`, `match_stride`, `match_msaa`, `match_msaa_quality` and the draw call options `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count` and `match_instance_count`.

| Form | Meaning |
| ---- | ------- |
| `1024`, `= 1024` | Equal to 1024. |
| `>= 256`, `<= 1024`, `> 0`, `< 4096`, `!0` | One comparison, as before. |
| `!1024` | Not 1024. |
| `256 \| 512 \| 1024` | Any of these. |
| `>= 256 & <= 1024` | Both bounds. |
| `256:1024` | An inclusive range. |
| `!256:1024` | Outside the inclusive range. |
| `256:1024 \| 4096` | A range in a list. |
| `256:2048 & !1024` | A range without one value. |

`&` binds tighter than `|`, so `>= 256 & <= 512 | 4096` is the range 256 to 512, or 4096. Spaces around the operators are optional.

Each term can still use a resource field and a multiplier, such as `width / 2` or `res_width * 2`, and a range can use them: `width / 2 : width`. The fields are `width`, `height`, `depth`, `array`, `res_width` and `res_height`. A field can be multiplied by a second field first, as in `res_width * res_height * 4`.

Draw call options never match a value that reads a resource field.

An option also limits the resource types that can match:

| Option | Resource types |
| ------ | -------------- |
| `match_byte_width`, `match_stride` | Buffers. |
| `match_format`, `match_width`, `match_mips` | Textures. |
| `match_height` | 2D and 3D textures. |
| `match_depth` | 3D textures. |
| `match_array` | 1D and 2D textures. |
| `match_msaa`, `match_msaa_quality` | 2D textures. |

## Names

`match_format`, `match_usage` and `match_type` take names joined by `|`, and `!` excludes a name. Join exclusions with `&`: `!staging & !dynamic` excludes both, while `!staging | !dynamic` matches everything.

```ini
match_format = BC7_UNORM | BC7_UNORM_SRGB
match_usage = !staging
match_type = texture2d | texture3d
```

| Option | Names |
| ------ | ----- |
| `match_usage` | `default`, `immutable`, `dynamic`, `staging`. The `D3D11_USAGE_` prefix is optional. |
| `match_type` | `buffer`, `texture1d`, `texture2d`, `texture3d`. The `D3D11_RESOURCE_DIMENSION_` prefix is optional. |
| `match_format` | [DXGI_FORMAT](https://learn.microsoft.com/en-us/windows/win32/api/dxgiformat/ne-dxgiformat-dxgi_format) names. The `DXGI_FORMAT_` prefix is optional. |

Names take no ranges and no bounds. `match_type = !buffer` allows every type except a buffer.

## Flags

`match_bind_flags`, `match_cpu_access_flags` and `match_misc_flags` take a list joined by `|`. Each item keeps the old flag syntax, so one item can hold several flags.

| Form | Meaning |
| ---- | ------- |
| `shader_resource render_target` | Exactly these flags and no others. |
| `+shader_resource -render_target` | `shader_resource` is set and `render_target` is not. Other flags do not matter. |
| `0x28` | Exactly this value. |
| `0x<value> / 0x<mask>` | Compares only the bits in the mask. `0x8 / 0xc` matches when `0x8` is set and `0x4` is not. |
| `0` | No flags. |

```ini
match_bind_flags = shader_resource | shader_resource render_target
match_bind_flags = +shader_resource | +render_target
```

| Option | Names |
| ------ | ----- |
| `match_bind_flags` | See [Bind Flags](../resources/resource-declaration.md#bind-flags). |
| `match_cpu_access_flags` | `write`, `read`. |
| `match_misc_flags` | See [Misc Flags](../resources/resource-declaration.md#misc-flags). |

## Hashes

`match_hash` and `match_dhash` of a filter take hex values joined by `|`, each with an optional `0x` prefix. Texture hashes have up to 8 digits and dHashes up to 16.

## Fuzzy Matching

`match_dhash` compares the dHash of each candidate texture with the reference. The distance is the number of bits that differ between the two 64-bit values, from 0 to 64. When only one of the two hashes is 0, the distance is 64.

`match_confidence` sets the threshold. Its default is `0.75`, and values outside `0` to `1` are clamped. The largest accepted distance is `floor((1 - match_confidence) * 64)`, so the default accepts up to 16 differing bits. A candidate matches when its distance is at most that limit.

```ini
[FilterTexture]
match_dhash = 8cb4796369a42c84|1363895a02495a04
match_confidence = 0.90
```

With a list, the smallest distance to any reference counts. Here the limit is 6 bits. See [Texture Filtering - Advanced](texture-filtering-advanced.md#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it) for the conversion and tuning.

## Slot Matching

`->Match(...)` tests a slot against Filter sections and texture hashes. Combine them with `|`, `&`, `^`, `~` and parentheses. It returns `1` or `0`.

```ini
if ps-t0->Match(FilterEyes | cafe86c8)
    ps-t0 = ref ResourceEyesHighRes
endif
```

The operators, operand rules and limits are in [Matching a Slot Against Filters and Hashes](slot-match.md).

## Errors

A list is a value with `|`, `&` or `:`, or a name option with `!`. A list with an empty range such as `1024:256`, a range or bound on a name, an unknown name or any other bad syntax gives a warning when the ini loads. The option then matches nothing, and so does the section.

A single value that cannot be parsed gives a warning, and the result depends on the option:

- A number option uses the part read before the error. A value with no leading number or field compares with 0, using the written operator.
- A divider of 0 is ignored.
- An unknown `match_format` name is ignored in a `[TextureOverride]`. A `[Filter]` with it matches nothing.
- An unknown `match_usage` name matches `default`.
- An unknown `match_type` name is ignored.
- An unknown or repeated flag makes the DLL ignore the whole flag option.
- A bad `match_hash` makes the filter match nothing.
- An invalid `match_dhash` never matches. In a list joined by `|`, the valid entries still match.

A section whose options exclude each other, such as `match_type = buffer` with `match_width`, logs `Section can never match any resources` and is skipped.
