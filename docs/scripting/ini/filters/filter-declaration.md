# Filter Declaration

Filters are declared using a dedicated `[Filter]`-type section. Each filter section must have a unique name, such as `[FilterTexture]`.

```ini
[FilterTexture]
match_dhash = 1363895a02495a04
match_format = BC7_UNORM
match_confidence = 0.75
```

## Filter Options

| Option | Default | Description |
| ------ | -------- | ----------- |
| `match_dhash` | - | Reference texture dHash. A list joined by `\|` is allowed; the smallest distance counts. A bad item is left out with a warning. |
| `match_format` | - | Restricts matching to slots whose texture SRV format matches the specified `DXGI_FORMAT`. A list is allowed. |
| `match_confidence` | `0.75` | Minimum required dHash similarity, from `0.0` to `1.0`. Values outside this range are clamped to it. A value that is not a number gives the default. |
| `match_hash` | - | Matches resources with one of these hashes. This is the hash of the whole resource, also for vertex and index buffers when `track_region_hashes` is on, where `hash =` compares the region hash. A list joined by `\|` is allowed. |
| `match_priority` | `0` | Orders the filters of a [filter pool](../pools/filter-pools.md) when more than one matches. `ps-t[Filter]`, `src-ps-t[Filter]` and `->Match(...)` on a slot ignore it. |
| `match_type`, `match_usage` | - | Resource type and usage, with the names of [Match Option Syntax](match-syntax.md). |
| `match_width`, `match_height`, `match_depth`, `match_mips`, `match_array`, `match_byte_width`, `match_stride`, `match_msaa`, `match_msaa_quality` | - | Size and count of the resource, as numbers in [Match Option Syntax](match-syntax.md). |
| `match_bind_flags`, `match_cpu_access_flags`, `match_misc_flags` | - | Resource flags, as in [Match Option Syntax](match-syntax.md). |
| `match_first_vertex`, `match_first_index`, `match_first_instance`, `match_vertex_count`, `match_index_count`, `match_instance_count` | - | Draw call values. They match only inside a draw call. |

All options of a filter must match. Lists and ranges are described in [Match Option Syntax](match-syntax.md).

Filters do not default `match_usage` to `default` the way `[TextureOverride]` sections do.

The checks run in this order: `match_hash`, the description options, the draw call options, and `match_dhash` last. The dHash is only calculated when the other options matched. The draw call options need a draw call, so a filter that has them never matches where there is none.

A filter with no option, or with only `match_confidence` or `match_priority`, compares the dHash against 0. It matches only textures whose dHash is 0, unless `match_confidence` is `0`, which accepts every texture that has a dHash. A filter with any other option, `match_format` included, has no dHash condition unless it has `match_dhash`. A filter with only `match_format` matches every texture of that format.

## Difference Hash (DHash)

Specifies the 64-bit [dHash](texture-filtering-advanced.md#1-what-is-dhash) used as the reference for texture matching.

The value can be obtained from the original texture's entry in the dumped `log.txt`.

Use `match_dhash`:
```ini
[FilterTexture]
match_dhash = 1363895a02495a04
```

A smaller [Hamming distance](texture-filtering-advanced.md#2-what-is-hamming-distance) between the reference dHash and a candidate texture indicates a closer match.

## DXGI Format

Optionally restricts matching to textures with a particular DXGI format.

Use `match_format`:
```ini
[FilterTexture]
match_dhash = 1363895a02495a04
match_format = BC7_UNORM
```

When specified, slots with a different SRV format are excluded from matching. The format of the resource itself is used when there is no SRV or its format is `UNKNOWN`.

## Confidence

Sets the minimum required [dHash similarity](texture-filtering-advanced.md#3-hamming-distance-as-a-similarity-score). The value ranges from `0.0` to `1.0`; the default is `0.75`.

Use `match_confidence`:
```ini
[FilterTexture]
match_dhash = 1363895a02495a04
match_confidence = 0.90
```

Higher values require a closer match. The limit on the dHash distance is `floor((1 - match_confidence) * 64)`, and a distance equal to the limit matches. A value of `1.0` allows only an identical dHash.

## Filter Index

`[TextureOverride]` takes `filter_index`, a number. It is not set by default.

```ini
[TextureOverrideEyes]
hash = cafe86c8
filter_index = 3
```

A resource target such as `ps-t0` in a condition gives the value:

```ini
[ResourceEyesHighRes]
filename = EyesHighRes.dds

[CommandListEyes]
if ps-t0 == 3
    ps-t0 = ref ResourceEyesHighRes
endif
```

The value comes from the matching [TextureOverride] that sets `filter_index` and has the highest `match_priority`. With equal priorities, the section whose name comes last in alphabetical order wins.
A match by `match_` options wins over a match by `hash`, whatever the priorities.

When no value is found, the slot reads:

- `0` when no [TextureOverride] matches the resource.
- `1` when a [TextureOverride] matches but none of the matches sets `filter_index`.
- `-0.0` when the slot holds no resource. It equals `0` in a comparison.

> See [Texture Filtering - Advanced](texture-filtering-advanced.md#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it) for practical tuning guidance and the confidence-to-Hamming-distance conversion.
