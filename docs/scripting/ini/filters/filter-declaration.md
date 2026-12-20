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
| `match_dhash` | - | Reference texture dHash. A list joined by `\|` is allowed; the smallest distance counts. |
| `match_format` | - | Restricts matching to slots whose texture SRV format matches the specified `DXGI_FORMAT`. A list is allowed. |
| `match_confidence` | `0.75` | Minimum required dHash similarity, from `0.0` to `1.0`. |
| `match_hash` | - | Matches textures with one of these hashes, the hash that `hash =` compares. |
| `match_priority` | `0` | Orders filters that match the same resource, as in `[TextureOverride]`. |
| Other `match_` options | - | Every `match_` option of `[TextureOverride]`, with the same syntax: description options such as `match_width` and `match_type`, and the draw call options. |

All options of a filter must match. Lists and ranges need this version or newer; see [Match Option Syntax](match-syntax.md).

Filters do not default `match_usage` to `default` the way `[TextureOverride]` sections do.

The checks run in this order: `match_hash`, the description options, the draw call options, and `match_dhash` last. The dHash is only calculated when the other options matched. The draw call options need a draw call, so a filter that has them never matches where there is none.

A filter with no option, or with only `match_confidence`, compares the dHash against 0 as before, so it matches only textures whose dHash is 0. A filter with any other option, `match_format` included, has no dHash condition unless it has `match_dhash`. A filter with only `match_format` matches every resource of that format.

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

When specified, slots with a different SRV format are excluded from matching.

## Confidence

Sets the minimum required [dHash similarity](texture-filtering-advanced.md#3-hamming-distance-as-a-similarity-score). The value ranges from `0.0` to `1.0`; the default is `0.75`.

Use `match_confidence`:
```ini
[FilterTexture]
match_dhash = 1363895a02495a04
match_confidence = 0.90
```

Higher values require a closer match. 

> See [Texture Filtering — Advanced](texture-filtering-advanced.md#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it) for practical tuning guidance and the confidence-to-Hamming-distance conversion.
