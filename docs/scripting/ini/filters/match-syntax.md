# Match Option Syntax

The `match_` options of `[TextureOverride]` and `[Filter]` sections share one value syntax. Lists, ranges and exclusions need this version or newer; older versions read only a single value per option.

A single value works as before, so existing sections keep their meaning.

## Numbers

This applies to `match_width`, `match_height`, `match_depth`, `match_mips`, `match_array`, `match_byte_width`, `match_stride`, `match_msaa`, `match_msaa_quality` and the draw call options `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count` and `match_instance_count`.

| Form | Meaning |
| ---- | ------- |
| `1024` | Equal to 1024. |
| `>= 256`, `<= 1024`, `> 0`, `< 4096`, `!0` | One comparison, as before. |
| `!1024` | Not 1024. |
| `256 \| 512 \| 1024` | Any of these. |
| `>= 256 & <= 1024` | Both bounds. |
| `256:1024` | An inclusive range. |
| `256:1024 \| 4096` | A range in a list. |
| `256:2048 & !1024` | A range without one value. |

`&` binds tighter than `|`, so `>= 256 & <= 512 | 4096` is the range 256 to 512, or 4096. Spaces around the operators are optional.

Each term can still use a resource field and a multiplier, such as `width / 2` or `res_width * 2`, and a range can use them: `width / 2 : width`.

Draw call options never match a value that reads a resource field.

## Names

`match_format`, `match_usage` and `match_type` take names joined by `|`, and `!` excludes a name.

```ini
match_format = BC7_UNORM | BC7_UNORM_SRGB
match_usage = !staging
match_type = texture2d | texture3d
```

Names take no ranges and no bounds. `match_type = !buffer` allows every type except a buffer.

## Flags

`match_bind_flags`, `match_cpu_access_flags` and `match_misc_flags` take a list joined by `|`. Each item keeps the old flag syntax, so one item can hold several flags.

```ini
match_bind_flags = shader_resource | shader_resource render_target
match_bind_flags = +shader_resource | +render_target
```

## Hashes

`match_hash` and `match_dhash` of a filter take hex values joined by `|`, each with an optional `0x` prefix. Texture hashes have up to 8 digits and dHashes up to 16.

## Errors

A list is a value with `|`, `&` or `:`, or a name option with `!`. A list with an empty range such as `1024:256`, a range or bound on a name, an unknown name or any other bad syntax gives a warning when the ini loads. The option then matches nothing, and so does the section.

A single value that cannot be parsed gives a warning, and the result depends on the option:

- A number option uses the part read before the error. A value with no leading number or field compares with 0, using the written operator.
- An unknown `match_format` name is ignored in a `[TextureOverride]`. A `[Filter]` with it matches nothing.
- An unknown `match_usage` name matches `default`.
- An unknown `match_type` name or a bad flag is ignored.
- A bad `match_hash` makes the filter match nothing.
- A bad `match_dhash` is ignored.
