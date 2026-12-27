# Filter Pools

A filter pool is keyed by [Filter](../filters/filter-declaration.md) sections instead of numbers. It stores custom resources and variables under filters. `Pool->Match(x)` returns the stored resource whose filter matches `x`, and `$Pool->Match(x)` returns the stored variable. An entry can also hold a [sound](sounds.md). The file of a resource is loaded only when it is matched.

```ini
[Filter.Alice.Icon]
match_hash = 11112222

[Filter.Bob.Icon]
match_hash = 33334444

[Resource.Alice.Icon]
filename = Alice\Icon.dds

[Resource.Bob.Icon]
filename = Bob\Icon.dds

[PoolIcons]
pool_index_type = filter

[Constants]
post Run = CommandListSetupIcons

[CommandListSetupIcons]
PoolIcons[Filter.Alice.Icon] = ref Resource.Alice.Icon
PoolIcons[Filter.Bob.Icon]   = ref Resource.Bob.Icon

[ShaderOverrideMenu]
hash = 0123456789abcdef
Run = CommandListShowIcon

[CommandListShowIcon]
ps-t0 = PoolIcons->Match(ps-t0)
```

Without the pool, every icon would need its own TextureOverride. Here the one assignment loads only the icon of the character in `ps-t0`.

Variables work the same way. This pool gives each icon a number, and -1 to every other texture:

```ini
[PoolIds]
pool_index_type = filter
pool_variable_default_value = -1

[Constants]
global $id
post Run = CommandListSetupIds

[CommandListSetupIds]
$PoolIds[Filter.Alice.Icon] = 40
$PoolIds[Filter.Bob.Icon]   = 40
$PoolIds[Filter.Bob.Icon]  += 1

[ShaderOverrideReadId]
hash = 0123456789abcdef
Run = CommandListReadId

[CommandListReadId]
$id = $PoolIds->Match(ps-t0)

if $id == 40
    ; ps-t0 holds Alice's icon.
elif $id == -1
    ; No entry matches ps-t0.
endif
```

## Declaring

Set `pool_index_type = filter` in the `[Pool]` section. A filter pool has one entry per filter and no element count. Its `pool_size` is forced to 1 internally, so the size you set has no effect: a `pool_size` above 1 logs a warning and is ignored.

The pool has no entry limit. Every filter that is stored keeps its own entry, and entries are never evicted.

Filter pools do not expire entries: a `pool_expiration_timeout_frames` of 0 or more logs a warning and is ignored, and `pool_expiration_reset_elements` and `pool_expiration_refresh_on_read` have no effect. A `pool_size` below 1 leaves the pool undeclared, and the section gives no warning.

`pool_variable_default_value` is what a variable reads when its entry is not set or when nothing matches. It is 0 if left out.

A minimal filter pool stores one value and reads it back:

```ini
[Filter.Alice.Icon]
match_hash = 11112222

[PoolTags]
pool_index_type = filter

[CommandListTag]
$PoolTags[Filter.Alice.Icon] = 1
; 1 when ps-t0 matches Alice's filter, otherwise 0.
local $tag = $PoolTags->Match(ps-t0)
```

## Storing

| Line | Effect |
| ---- | ------ |
| `Pool[Filter.X] = ref Resource.Y` | Store a link to the custom resource under the filter. |
| `Pool[Filter.X] = Resource.Y` | Same, with the usual rules for the missing keyword, which lead to a reference. |
| `Pool[Filter.X] = Sound.Z` | Store a link to the [sound](sounds.md) under the filter. |
| `$Pool[Filter.X] = expression` | Store the value of the expression under the filter. `null` stores the default value and keeps the entry. |
| `$Pool[Filter.X] += expression` | [Compound assignment](../expressions/operators.md#compound-assignment-operators) with any of its operators. An entry that is not set starts from the default value. |
| `Pool[Filter.X] = null` | Remove the entry, whatever it holds. |
| `Pool = null` | Remove every entry. |

Storing again under the same filter replaces the resource or the value and keeps the entry's position. Storing a resource loads nothing: the pool keeps a link to the custom resource, not a view of it.

A key must be a filter with at least one `match_hash` or `match_dhash`, since a filter without them would match every resource. The filter can be declared later in the ini or in another file, with the same namespace rules as other filter references. The value of a resource entry must be a custom resource: `copy` and the other [copy options](../commands/copy.md#options) are rejected, since there is nothing to copy at the time of storing.

### Variables

`$Pool[Filter.X]` reads and writes the variable of one entry, without a match. It can stand wherever a [pool variable](variables.md#pool-variable-access) is valid: in expressions, conditions, on the right side of an assignment, in command arguments and as the destination of `Store`. The first write creates the entry, after the right side is evaluated, so `$Pool[Filter.X] = $Pool->Match(x)` cannot match the entry it creates. Reading an entry that is not set gives the default value and creates nothing.

### Resources and variables in one pool

An entry is an ordinary pool element, so [`pool_element_type_switch_reset`](declaration.md#element-types) applies. With the default of 1, storing a variable under a filter drops the resource stored there, and storing a resource sets the variable back to the default value. With 0 the entry keeps both:

```ini
[PoolIcons]
pool_index_type = filter
pool_element_type_switch_reset = 0

[Constants]
post Run = CommandListSetupIcons

[CommandListSetupIcons]
PoolIcons[Filter.Alice.Icon]  = ref Resource.Alice.Icon
$PoolIcons[Filter.Alice.Icon] = 40
```

## Matching

`Pool->Match(x)` takes any slot or resource that [`->Match`](../filters/slot-match.md) accepts as its operand, such as `ps-t0`, `vb0` or `Resource.Name`. It can stand wherever a resource is valid as a source, except as an indirect argument buffer:

```ini
ps-t0 = PoolIcons->Match(ps-t0)
Resource.Copy = copy PoolIcons->Match(ps-t1)
```

The matched resource behaves as if it stood on the right side of the assignment, so `ps-t0 = PoolIcons->Match(ps-t0)` acts like `ps-t0 = Resource.Alice.Icon` when Alice's filter matches. That covers when the file is loaded, whether it loads in the background, what is bound while it is pending, `copy` against `ref` and how long the resource lives.

When no entry matches, the matching entry holds no resource, or the operand is empty, the assignment does nothing and the target keeps its binding. This differs from assigning an empty resource, which unbinds the target.

As a condition, `if PoolIcons->Match(ps-t0)` is true when an entry matches, whether it holds a resource or a variable. It loads nothing.

`$Pool->Match(x)` takes the same operands and gives the variable of the matching entry. It can stand wherever `$Pool[Filter.X]` can be read. When no entry matches, or the operand is empty, it gives the default value.

### Which entry wins

When several entries match, the entry is chosen by these rules in order:

1. The higher `match_priority` of the filter.
2. An exact `match_hash` over a `match_dhash` match.
3. The smaller dHash distance. A filter without `match_dhash` counts as distance 0.
4. The entry stored first.

Rule 1 comes first, so between entries with different priorities only `match_priority` decides.

Resources and variables compete in the same list: `Pool->Match(x)` and `$Pool->Match(x)` pick the same entry for the same `x`. If that entry holds only the other kind, the read acts as if nothing matched: `$Pool->Match(x)` gives the default value, and an assignment from `Pool->Match(x)` does nothing. The next best entry is not tried.

### Cost

Entries with a `match_hash` are found by binary search in a sorted hash index. The others are checked in order, cheapest options first, and the dHash of the operand is calculated at most once per `Match`. Adding or removing an entry rebuilds the index. Storing again under a filter that already has an entry does not. After any filter is reassigned, whether it is a key or not, the next `Match` rebuilds it.

## Rejected

These forms give a warning at load time and the line is skipped:

* A filter key on a pool of another type. The warning says to add `pool_index_type = filter`.
* A number key on a filter pool. The warning says to write `[Filter.Name]` as the key.
* `Pool->Match(x)` as an indirect argument buffer.
* `Pool[Filter.X] = copy ...` and every other copy option except `ref`.
* A key filter without `match_hash` or `match_dhash`.
* `Pool->Match(x)` as a destination, or on a pool of another type.
* `$Pool->Match(x)` as a destination, also of `Store`, `store_async` or a compound assignment. The warning says to write `$Pool[Filter.Name] = value`.
* `$Pool` on its own, as a value or in `$Pool = 40`: it names no entry. `$Pool = null` removes every entry, like `Pool = null`.
* `Pool`, `$Pool[Filter.X]` or `$Pool->Match(x)` assigned to a slot or resource. A resource is assigned with `Pool->Match(x)`.
* `Pool[Filter.Name]->Match(x)` and `Pool[0]->Match(x)`: an entry is picked for a resource with `Pool->Match(x)`.
* `*` and `a:b` ranges, for resources and variables.
* `ps-t0 = $Pool`, which [binds the variables](variables.md#binding-pool-variables-to-a-shader) of other pools as a buffer.
* `Pool[Filter.X]` as a source: a resource is read with `Pool->Match(x)`. `$Pool[Filter.X]` can be read.
* A key that names no Filter section.
* Pool to pool copy, in either direction, and `copy_desc` involving a filter pool.
* `Pool->Match(x)` assigned to a slot filter, a slot range or a pool range.

`pool_persist_variables` gives a warning and is turned off, since only `ring` pools can persist variables.

`Pool[ps-t0]` on a pool of another type is the dynamic index lookup.
