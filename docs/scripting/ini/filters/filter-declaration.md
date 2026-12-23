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
| `match_dhash` | - | Reference texture dHash. |
| `match_format` | - | Restricts matching to slots whose texture SRV format matches the specified `DXGI_FORMAT`. |
| `match_confidence` | `0.75` | Minimum required dHash similarity, from `0.0` to `1.0`. Values outside this range are clamped to it. |

A filter always compares the dHash. The format is checked first, so the dHash is only calculated for textures with the right format. Without `match_dhash`, the reference dHash is 0.

[Match Option Syntax](match-syntax.md) lists the accepted values.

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

The value comes from the matching [TextureOverride] that sets `filter_index` and has the highest `match_priority`.
A match by `match_` options wins over a match by `hash`, whatever the priorities.

When no value is found, the slot reads:

- `0` when no [TextureOverride] matches the resource.
- `1` when a [TextureOverride] matches but none of the matches sets `filter_index`.
- `-0.0` when the slot holds no resource. It equals `0` in a comparison.

> See [Texture Filtering - Advanced](texture-filtering-advanced.md#4-how-match_confidence-becomes-a-distance-limit-and-how-to-tune-it) for practical tuning guidance and the confidence-to-Hamming-distance conversion.
