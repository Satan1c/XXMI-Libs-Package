# Filter Operations

A filter can be the target of a few operations that affect the filter as a whole.

## Filter References

A Filter section can act as a proxy to another Filter section.

### `FilterFoo = ref FilterBar`

Turns `FilterFoo` into a proxy to `FilterBar`.

While proxy mode is active, operations using `FilterFoo` resolve to the referenced filter `FilterBar`.

The target is taken at the moment the line runs, and the line runs in the `pre` list only. If `FilterBar` is a proxy itself at that moment, `FilterFoo` takes its target instead. If `FilterBar` was not a proxy at that moment and becomes one later, `FilterFoo` follows it. A reference that would point a filter to itself is ignored, with the notice `Ignoring cyclic filter reference`.

`ref` is the default, so `FilterFoo = FilterBar` does the same. `copy` and `copy_desc` are not supported for filters: the line gives a warning and is ignored.

```ini
[FilterFoo]

[FilterBar]
match_format = DXGI_FORMAT_BC7_UNORM

[CommandListExample]
; Returns FilterFoo's default enum value `DXGI_FORMAT_UNKNOWN`
local $format = FilterFoo->Format
FilterFoo = ref FilterBar
; Returns proxied FilterBar's enum value `DXGI_FORMAT_BC7_UNORM`
$format = FilterFoo->Format
```

References can also be used to share filter definitions between command lists and avoid repeating matching criteria.

## Filter Proxy Reset

### `FilterFoo = null`

Disables proxy mode on `FilterFoo`.

After proxy mode is unset, `FilterFoo` uses its own declared filter fields again.

```ini
[CommandListExample]
; Returns FilterFoo's default enum value `DXGI_FORMAT_UNKNOWN`
local $format = FilterFoo->Format
FilterFoo = ref FilterBar
; Returns proxied FilterBar's enum value `DXGI_FORMAT_BC7_UNORM`
$format = FilterFoo->Format
FilterFoo = null
; Returns FilterFoo's default enum value `DXGI_FORMAT_UNKNOWN`
$format = FilterFoo->Format
```
