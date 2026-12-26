# Pool Operations

A pool itself, without an element index, can be the target of a few operations that affect the pool as a whole.

| Operation                    | Effect                                                                 |
| ---------------------------- | ---------------------------------------------------------------------- |
| `PoolFoo = ref PoolBar`      | Turn `PoolFoo` into a proxy of `PoolBar`. See [Pool Reference](#pool-reference). |
| `PoolFoo = copy_desc PoolBar`| Copy the configuration of `PoolBar` into `PoolFoo`. See [Pool Descriptor Copy](#pool-descriptor-copy). |
| `PoolFoo = null`             | Drop the proxy, or clear the pool's index state. See [Pool Reset](#pool-reset). |
| `PoolFoo = ResourceFoo`      | Write the resource into every element, same as `PoolFoo[*] = ResourceFoo`. See [Full Range Operations](resources.md#full-range-operations). |

`PoolFoo = copy PoolBar` is not supported: a whole pool has no resource of its own to copy, so the line is rejected with a warning. To copy the resources of a pool, copy its elements one by one or as a [pool range](resources.md#pool-to-pool-ranges), which accepts `copy`, `ref` and the other [copy options](../commands/copy.md#options):

```ini
; Full copy of PoolBar elements 0-3
PoolFoo[0:3] = copy PoolBar[0:3]
; Reference copy, skipping null elements
PoolFoo[0:3] = ref PoolBar[0:3] unless_null
```

## Pool Reference

### `PoolFoo = ref PoolBar`

Turns `PoolFoo` into a proxy of `PoolBar`. From then on, every access to `PoolFoo` is redirected to `PoolBar`, including element resources, variables, ranges, [metadata](pool-metadata.md) and full range operations:

```ini
[PoolFoo]
pool_size = 4

[PoolBar]
pool_size = 8

[CommandListFoo]
PoolFoo = ref PoolBar

; Assigns PoolBar[0]
PoolFoo[0] = ref vs-cb0
; Reads $PoolBar[3]
local $x = $PoolFoo[3]
; Reads 8, the size of PoolBar.
local $size = PoolFoo->Size
```

`ref` is the default copy type, so `PoolFoo = PoolBar` is equivalent.

The proxy always resolves to the root of the chain: if `PoolBar` is itself a proxy of `PoolBaz`, `PoolFoo` is redirected to `PoolBaz` directly. If `PoolBar` is a proxy when the line runs, a later change of `PoolBar` does not change `PoolFoo`. If `PoolBar` was not a proxy at that moment and becomes one later, `PoolFoo` follows it. A reference that would form a cycle (`PoolBar = ref PoolFoo` while `PoolFoo` is a proxy of `PoolBar`) is ignored, with the notice `Ignoring cyclic pool reference`.

The proxy is a runtime state and can be changed at any time. This allows a command list to be written against one pool name and switched between several backing pools:

```ini
if $mode == 1
    PoolActive = ref PoolLeft
else
    PoolActive = ref PoolRight
endif

; Same code for both pools:
ps-t[0:3] = ref PoolActive[0:3]
```

The bind flags of the `[PoolFoo]` template are propagated to `PoolBar` at parse time, so resources of `PoolBar` can be bound everywhere `PoolFoo` is bound.

`PoolFoo`'s own elements are not touched by the reference and become accessible again once the proxy is dropped with `PoolFoo = null`.

> `@PoolFoo` returns the identity of the pool it currently resolves to, so `@PoolFoo == @PoolBar` checks whether `PoolFoo` is a proxy of `PoolBar`. It is also true when both are proxies of a third pool.

## Pool Descriptor Copy

### `PoolFoo = copy_desc PoolBar`

Copies the configuration of `PoolBar` into `PoolFoo`, without copying any elements:

* `pool_size`, `pool_index_type` and `pool_lazy_initialization`
* `pool_spatial_radius`
* `pool_expiration_timeout_frames` and `pool_expiration_reset_elements`
* `pool_allocate_slot_on_missing`, `pool_expiration_refresh_on_read` and `pool_element_type_switch_reset`
* [Template resource](resources.md#template-resource) options, initial data and `format`
* [Variable template](variables.md): `pool_variable_default_value` and `pool_persist_variables`

If `PoolFoo` was a proxy, the proxy is dropped first. `PoolFoo` forgets its keys, and the pool is re-initialized with the new size. If `PoolBar` is a proxy, the pool it refers to is copied.

Elements that were already initialized keep their contents and resource options, and their expiration timeout starts again at the copy. With `pool_lazy_initialization = 0` in the copied configuration, they keep their resources, and every variable is reset to `pool_variable_default_value`.

```ini
[PoolTemplateA]
pool_size = 16
pool_index_type = fifo
pool_expiration_timeout_frames = 2

[PoolWork]
pool_size = 1

[CommandListSetup]
; PoolWork is now a 16 element FIFO pool with expiration.
PoolWork = copy_desc PoolTemplateA
```

## Pool Reset

### `PoolFoo = null`

If `PoolFoo` is a proxy, drops the proxy and does nothing else: the pool's own elements and index state are back as they were before `PoolFoo = ref ...`.

Otherwise, clears the pool's index state:

* `filter` pools remove every entry.
* `fifo` and `spatial` pools forget all key assignments, and the FIFO eviction order restarts from the first element.
* [Expiration](declaration.md#element-expiration) records are cleared. In a pool with an expiration timeout, every element then counts as expired. With `pool_expiration_reset_elements = 1` (default), all elements are reset at the next expiration check, which runs once per frame on the first access to the pool.

Element resources and variables are not reset by the operation itself. Use the [full range operations](variables.md#full-range-operations) for that:

```ini
; Forget keys and expiration.
PoolFoo = null
; Set every resource to null.
PoolFoo[*] = null
; Set every variable to pool_variable_default_value.
$PoolFoo[*] = null
```

After `PoolFoo[*] = null` the elements give no template data until they are assigned or the config is reloaded. See [Pool Resources](resources.md#full-range-operations).
