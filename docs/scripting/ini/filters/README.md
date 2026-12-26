# Filters

The **XXMI DLL** provides the `Filter` section for defining reusable criteria that identify existing resources.

Their main use is identifying textures bound to pixel shader resource slots (`ps-t`) by their dHash (difference hash), which follows the visual content.

Filters also match by resource hash, format, type, usage, size, flags and draw call values. [Filter Options](filter-declaration.md#filter-options) lists every option.

A `Filter` describes **what to match**; a [Resource section](../resources/README.md) describes **what to bind as a replacement**. Filters identify resources already used by the game, while Resources provide the replacements.

## When to Use

Use a Filter when a texture override must find a texture by its content rather than by its slot or resource hash. The dHash is computed from the texture's pixels, so the match follows what the texture looks like.

A resource with a known hash needs no Filter.

## Topics

- [Declaration](filter-declaration.md) - how to define a Filter and specify its matching criteria.
- [Match Option Syntax](match-syntax.md) - lists, ranges and exclusions in `match_` options.
- [Slot Match](slot-match.md) - `->Match(...)` tests the resource in a slot against filters and texture hashes.
- [Metadata](filter-metadata.md) - metadata exposed by Filter sections.
- [Operations](filter-operations.md) - operations for applying and working with Filter matches.
- [Texture Filtering](texture-filtering.md) - practical guide to replacing textures using Filters.
- [Texture Filtering - Advanced](texture-filtering-advanced.md) - dHash similarity, Hamming distance, and confidence tuning.
