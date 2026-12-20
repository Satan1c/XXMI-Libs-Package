# Filter Pools

A filter pool is keyed by [Filter](../filters/filter-declaration.md) sections instead of numbers. It stores custom resources under filters, and `Pool->Match(x)` returns the stored resource whose filter matches `x`. The file of that resource is loaded only when it is matched.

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

## Declaring

Set `pool_index_type = filter` in the `[Pool]` section. A filter pool has one entry per filter and no element count: a `pool_size` above 1 and a `pool_expiration_timeout_frames` of 0 or more are ignored with a warning, and `pool_expiration_reset_elements` and `pool_expiration_refresh_on_read` are ignored without one. A `pool_size` below 1 leaves the pool undeclared, and the section gives no warning.

## Storing

| Line | Effect |
| ---- | ------ |
| `Pool[Filter.X] = ref Resource.Y` | Store a link to the custom resource under the filter. |
| `Pool[Filter.X] = Resource.Y` | Same, with the usual rules for the missing keyword, which lead to a reference. |
| `Pool[Filter.X] = null` | Remove the entry. |
| `Pool = null` | Remove every entry. |

Storing again under the same filter replaces the resource and keeps the entry's position. Storing loads nothing: the pool keeps a link to the custom resource, not a view of it.

A key must be a filter with at least one `match_hash` or `match_dhash`, since a filter without them would match every resource. The filter can be declared later in the ini or in another file, with the same namespace rules as other filter references. The value must be a custom resource: `copy` and the other copy options are rejected, since there is nothing to copy at the time of storing.

## Matching

`Pool->Match(x)` takes any slot or resource that [`->Match`](../filters/slot-match.md) accepts as its operand, such as `ps-t0`, `vb0` or `Resource.Name`. It can stand wherever a resource is valid as a source, except as an indirect argument buffer:

```ini
ps-t0 = PoolIcons->Match(ps-t0)
Resource.Copy = copy PoolIcons->Match(ps-t1)
```

The matched resource behaves as if it stood on the right side of the assignment, so `ps-t0 = PoolIcons->Match(ps-t0)` acts like `ps-t0 = Resource.Alice.Icon` when Alice's filter matches. That covers when the file is loaded, whether it loads in the background, what is bound while it is pending, `copy` against `ref` and how long the resource lives.

When no entry matches, or the operand is empty, the assignment does nothing and the target keeps its binding. This differs from assigning an empty resource, which unbinds the target.

As a condition, `if PoolIcons->Match(ps-t0)` is true when an entry matches. It loads nothing.

### Which entry wins

When several entries match, the entry is chosen by these rules in order:

1. The higher `match_priority` of the filter.
2. An exact `match_hash` over a `match_dhash` match.
3. The smaller dhash distance.
4. The entry stored first.

Rule 1 comes first to be consistent with TextureOverride sections, which also sort by priority before anything else.

### Cost

Entries with a `match_hash` are found by binary search in a sorted hash index. The others are checked in order, cheapest options first, and the dhash of the operand is calculated at most once per `Match`. Storing or removing an entry rebuilds the index. After any filter is reassigned, whether it is a key or not, the next `Match` rebuilds it.

## Rejected

These forms give a warning at load time and the line is skipped:

* A filter key on a pool of another type. The warning says to add `pool_index_type = filter`.
* A number key on a filter pool. The warning says to write `[Filter.Name]` as the key.
* `Pool->Match(x)` as an indirect argument buffer.
* `Pool[Filter.X] = copy ...` and any other copy option.
* A key filter without `match_hash` or `match_dhash`.
* `Pool->Match(x)` as a destination, or on a pool of another type.
* `Pool[Filter.Name]->Match(x)` and `Pool[0]->Match(x)`: an entry is picked for a resource with `Pool->Match(x)`, and its key is write-only.
* Pool variables (`$Pool[...]`), `*` and `a:b` ranges, and `Pool[Filter.X]` as a source.
* Pool to pool copy, in either direction, and `copy_desc` involving a filter pool.
* `Pool->Match(x)` assigned to a slot filter, a slot range or a pool range.

`Pool[ps-t0]` on a pool of another type is the dynamic index lookup and is unchanged.
