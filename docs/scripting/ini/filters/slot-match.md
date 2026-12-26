# Matching a Slot Against Filters and Hashes

`->Match(...)` tests the resource in a slot against [Filter](filter-declaration.md) sections and texture hashes. It returns `1` when the expression holds and `0` otherwise, so it fits in an `if` or on the right side of an assignment.

```ini
if ps-t0->Match(FilterEyes | FilterEyebrows)
    ps-t0 = ResourceReplacement
endif

if ps-t0->Match(cafe86c8 | 70bde1e2)
    ; Either of two texture hashes.
endif

if ps-t0->Match((FilterEyes | cafe86c8) & ~FilterHidden)
    ; A filter or a hash, unless another filter matches too.
endif

$is_vertex_source = vb0->Match(cafe86c8)
```

## Operands

| Operand | Meaning |
| ------- | ------- |
| `FilterName` | True when the resource passes every option of the Filter section. The section can be declared later in the ini or in another file. Namespaces work as for other Filter references. |
| `cafe86c8`, `0xcafe86c8` | True when the hash of the whole resource is this value. `track_region_hashes` does not change it. |

A texture hash is exactly 8 hex digits with an optional `0x`. Inside `Match` it is always read as a hash, even `12345678`. Any other word is read as a Filter name. Filter names start with `Filter`, so `face` or `deadbeef0` gives an `Unknown filter` warning. A word that starts with a digit and is not a hash gives a `Not a texture hash` warning.

A resource without a hash never matches a hash operand. This holds for resources that XXMI creates itself, including custom resources filled by a script `copy`, and for the swap chain, the `iniparams` resource and the cursor resources. Filters still match them by description.

## Operators

| Operator | Meaning |
| -------- | ------- |
| `~x`, `!x` | Not. |
| `x & y` | Both. |
| `x ^ y` | Exactly one of them. |
| `x \| y` | Either or both. |
| `( )` | Grouping. |

From tightest to loosest: not, `&`, `^`, `|`, as in C. Spaces are optional.

`&` and `|` stop at the operand that decides the result, so a [dHash](texture-filtering-advanced.md) is calculated only when the operands before it leave the result open. Put cheap operands, such as hashes and filters with description options, first.

## Slots

`Match` works on every target that has `->` members and holds a resource: the `-t` and `-cb` slots of the `vs`, `hs`, `ds`, `gs`, `ps` and `cs` stages, `ps-u`, `cs-u`, `o`, `od`, `vb`, `ib`, `so`, `this`, the swap chain, `iniparams` and cursor targets, custom resources and pool elements. A slot in brackets such as `ps-t[$i]` works too.

A `src-` slot such as `src-ps-t0` tests what the game bound, even after a mod replaced it. See [Game Bindings](../resources/game-bindings.md#matching), also for taking a texture by filter.

An empty slot gives `0`, also with `~`: `ps-t0->Match(~FilterEyes)` does not hold when nothing is bound to `ps-t0`.

`null->Match(...)` always gives `0` and warns when the ini loads.

## Draw call options

Filter options that depend on the draw call, such as `match_vertex_count`, use the current draw call. Outside a draw call they do not match.

## Errors

An unknown Filter name, a number that is not a hash, a missing parenthesis or a missing operand gives a warning with the line when the ini loads, and the command is rejected like any other invalid expression.

An expression holds at most 256 operands and operators, nested at most 32 deep; each `(`, `~` and `!` adds a level.

`Pool[ps-t0]` is unchanged: a slot in the brackets of a pool is still the index into the pool, not a `Match`.
