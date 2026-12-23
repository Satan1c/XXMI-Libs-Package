# Match Option Syntax

The `match_` options of a `[TextureOverride]` section take one value each: a number, a name or a set of flags. A `[Filter]` section takes only `match_format`, `match_dhash` and `match_confidence`.

## Numbers

This applies to `match_width`, `match_height`, `match_depth`, `match_mips`, `match_array`, `match_byte_width`, `match_stride`, `match_msaa`, `match_msaa_quality` and the draw call options `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count` and `match_instance_count`.

| Form | Meaning |
| ---- | ------- |
| `1024` or `= 1024` | Equal to 1024. |
| `!1024` | Not 1024. |
| `>= 256`, `<= 1024`, `> 0`, `< 4096` | One comparison. |
| `width` | Equal to the width of the same resource. |
| `>= width / 2` | At least half the width. |
| `res_width * res_height * 4` | Four bytes for each pixel of the game resolution. |

The full form is `[ operator ] value` or `[ operator ] field [ * field ] [ * multiplier ] [ / divider ]`. The value, the multiplier and the divider are integers. The fields are `width`, `height`, `depth`, `array`, `res_width` and `res_height`. Put a space after a field name.

Draw call options never match a value that reads a resource field.

An option holds one comparison. To match either of two values, write two sections.

## Names

`match_format`, `match_usage` and `match_type` take one name.

```ini
match_format = BC7_UNORM
match_usage = immutable
match_type = texture2d
```

| Option | Names |
| ------ | ----- |
| `match_usage` | `default`, `immutable`, `dynamic`, `staging`. The `D3D11_USAGE_` prefix is optional. |
| `match_type` | `buffer`, `texture1d`, `texture2d`, `texture3d`. The `D3D11_RESOURCE_DIMENSION_` prefix is optional. |
| `match_format` | [DXGI_FORMAT](https://learn.microsoft.com/en-us/windows/win32/api/dxgiformat/ne-dxgiformat-dxgi_format) names. The `DXGI_FORMAT_` prefix is optional. |

## Flags

`match_bind_flags`, `match_cpu_access_flags` and `match_misc_flags` take flag names separated by spaces.

| Form | Meaning |
| ---- | ------- |
| `shader_resource render_target` | Exactly these flags and no others. |
| `+shader_resource -render_target` | `shader_resource` is set and `render_target` is not. Other flags do not matter. |
| `0x28` | Exactly this value. |
| `0` | No flags. |

## Fuzzy Matching

`match_dhash` of a `[Filter]` compares the dHash of each candidate texture with the reference. The distance is the number of bits that differ between the two 64-bit values, from 0 to 64.

`match_confidence` sets the threshold. Its default is `0.75`, and values outside `0` to `1` are clamped. The largest accepted distance is `floor((1 - match_confidence) * 64)`, so the default accepts up to 16 differing bits. A candidate matches when its distance is at most that limit.

```ini
[FilterTexture]
match_dhash = 8cb4796369a42c84
match_confidence = 0.90
```

Here the limit is 6 bits. See [Texture Filtering - Advanced](texture-filtering-advanced.md#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it) for the conversion and tuning.

## Errors

A value that cannot be parsed gives a warning when the INI loads. The result depends on the option:

- A number option uses the part read before the error. A value with no leading number or field compares with 0, using the written operator.
- A divider of 0 is ignored.
- An unknown `match_format` name is ignored in a `[TextureOverride]`. A `[Filter]` with it matches nothing.
- An unknown `match_usage` name matches `default`.
- An unknown `match_type` name is ignored.
- An unknown or repeated flag makes the DLL ignore the whole flag option.

A section whose options exclude each other, such as `match_type = buffer` with `match_width`, logs `Section can never match any resources` and is skipped.
