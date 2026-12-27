# Pool Metadata

Pool metadata can be accessed using three operators:

* `@` returns the identity of a pool or resolved pool resource.
* `->` returns attributes. Three of them are pool-specific: `->Index` and `->LastFrame` of a pool element and `->Size` of a pool. All other [resource attributes](../resources/resource-metadata.md), such as `->Stride` or `->Format`, work on a pool element exactly as on a custom resource.
* `#` is a short form: `#PoolFoo[$index]` is `PoolFoo[$index]->Index`, and `#PoolFoo` is `PoolFoo->Size`. `PoolFoo->Index` without an index also returns the pool size.

## Evaluation Modes

These forms of a pool target are accepted in the destination or source of an assignment. Each one resolves to a different value. The `@` and `->` forms are only valid as a source, except `->Volume` and `->Speed` of a sound.

| Form | Result | Missing entry | Example |
| --- | --- | --- | --- |
| `@PoolFoo` | Identity of the pool | Not applicable | `$pool_id = @PoolFoo` |
| `@PoolFoo[$index]` | Identity of the resource of the element, `0` when it is `null` | `fifo` and `spatial`: identity of the template resource | `$id = @PoolFoo[$index]` |
| `PoolFoo->Size` | Configured pool size | Not applicable | `$size = PoolFoo->Size` |
| `PoolFoo[$index]->Index` | Element index. For `fifo` and `spatial`, the element the key is assigned to | `-1` for an unassigned `fifo` or `spatial` key | `$index = PoolFooFIFO[$uid]->Index` |
| `PoolFoo[$index]->LastFrame` | Frame of the last update of the element, needs expiration | `-1` | `$frame = PoolFoo[$index]->LastFrame` |
| `PoolFoo[$index]` | Resource of the element | `fifo` and `spatial`: the template resource | `vs-cb0 = ref PoolFoo[$index]` |
| `PoolFoo[$index]->Volume` | [Property](../sounds/README.md#properties) of the sound of the element, as are `Speed`, `Position`, `Length`, `Playing` and `Status`. `Volume` and `Speed` can be assigned to, also for a [range](sounds.md#ranges) | `0` | `$volume = PoolFoo[$index]->Volume` |
| `$PoolFoo[$index]` | Variable of the element | `fifo` and `spatial`: `pool_variable_default_value` | `$x = $PoolFoo[$index]` |
| `PoolFoo[*]` | Resources of all elements, assignment target only | Not applicable | `PoolFoo[*] = null` |
| `$PoolFoo[*]` | Variables of all elements, assignment target only | Not applicable | `$PoolFoo[*] = 0` |
| `PoolFoo[a:b]` | Resources of elements `a` to `b`, both included | Not applicable | `PoolFoo[0:3] = ref ps-t[0:3]` |
| `$PoolFoo[a:b]` | Variables of elements `a` to `b`, both included | Not applicable | `$PoolFoo[0:3] = 0` |
| `$PoolFoo` | Variables of all elements. As a source, a [buffer](variables.md#binding-pool-variables-to-a-shader) for a `t` slot | Not applicable | `cs-t2 = $PoolFoo` |
| `PoolFilter[Filter.Name]` | Resource of the filter entry, assignment target only | Not applicable | `PoolFilter[Filter.Alice.Icon] = ref ResourceFoo` |
| `$PoolFilter[Filter.Name]` | Variable of the filter entry | `pool_variable_default_value` | `$PoolFilter[Filter.Alice.Icon] = 1` |
| `PoolFilter->Match(x)` | Resource of the entry whose filter matches `x` | See [Filter Pools](filter-pools.md) | `ps-t0 = ref PoolFilter->Match(ps-t0)` |
| `$PoolFilter->Match(x)` | Variable of the entry whose filter matches `x` | See [Filter Pools](filter-pools.md) | `$value = $PoolFilter->Match(ps-t0)` |

A lookup miss allocates nothing, unless `pool_allocate_slot_on_missing = 1` is set.

`Filter.Name` and `->Match(x)` are covered in [Filter Pools](filter-pools.md). `PoolFoo[*]`, `PoolFoo[a:b]` and their `$` forms are covered in [Variables](variables.md#full-range-operations), [Variable Ranges](variables.md#variable-ranges) and [Pool Resource Ranges](resources.md#pool-resource-ranges).

## Pool Resource Identity (`@`)

When used with a pool resource, `@` returns an identity value for the resolved resource.

```ini
$resource_id = @PoolFoo[$index]
```

The returned identity uniquely identifies the underlying resource buffer and can be compared with other resource identities.

For example:

```ini
if @PoolFoo[0] == @PoolFoo[1]
    ; Do something
endif
```

This condition is `true` when both pool resources reference the same underlying buffer.

The identity of a null resource is `0`, so two elements without a resource also compare equal. The identity is a 30-bit hash, so a match of two different buffers is unlikely but possible.

See [Resource Metadata → Resource Identity (`@`)](../resources/resource-metadata.md#resource-identity-) for details about resource identities.

## Pool Identity (`@`)

When applied directly to a pool, `@` returns an identity value for the pool object itself.

```ini
$pool_id = @PoolFoo
```

A pool that is a [proxy](pool-operations.md#pool-reference) of another pool returns the identity of the pool it resolves to.

## Pool Attributes (`->`)

`Index` and `LastFrame` apply to a pool element, `Size` applies to the pool itself. Any other `->` attribute on a pool element, e.g. `PoolFoo[$index]->Stride`, is the [resource attribute](../resources/resource-metadata.md) of the element's resource.

### `Index`

Returns the index of the pool element that the bracket value resolves to.

For Ring-indexed pools, this is the normalized index. For a pool with a size of `4`:

```ini
; Returns 3.
$index = PoolFoo[7]->Index
```

For FIFO-indexed pools, this is the element currently assigned to the specified UID:

```ini
$index = PoolFooFIFO[123.456]->Index
$index = PoolFooFIFO[$uid]->Index
```

This is useful when a script needs to determine which pool element was selected by FIFO assignment.

For a UID that is not assigned to any element, `Index` returns `-1` and does not allocate an element, unless `pool_allocate_slot_on_missing = 1` is set. With it, the read allocates an element and returns its index (see [Lookup Misses](declaration.md#lookup-misses)):

```ini
if PoolFooFIFO[$uid]->Index == -1
    ; $uid is not tracked yet
endif
```

`Index` is also accepted on non-pool targets, where it identifies what kind of resource the target is:

| Value      | Meaning                                              |
| ---------- | ---------------------------------------------------- |
| `0` and up | Index of the pool element                            |
| `-1`       | Pool [template resource](resources.md#template-resource), e.g. for an unassigned FIFO UID |
| `-2`       | Regular `[Resource]` (`ResourceFoo->Index`)          |
| `-3`       | Not a custom resource (`vs-t0->Index`)               |

See [Pool Index Types → FIFO](indexing.md#fifo-indexing) for more details about FIFO indexing.

### `LastFrame`

> **Experimental:** `->LastFrame` is experimental and its behavior may change.

Returns the frame of the last update of the pool element that the bracket value resolves to. The value compares with `FRAME_NUMBER`. See [Element Expiration](declaration.md#element-expiration) for what counts as an update.

`LastFrame` needs `pool_expiration_timeout_frames` set to `0` or more, because a pool records frames only for expiration.

It returns `-1` when there is no frame to return:

* The element was never written, it expired, or `PoolFoo = null` cleared the pool.
* The key of a `fifo` or `spatial` pool is not assigned to any element.
* The pool has no expiration.
* The target is not a pool element, e.g. `ResourceFoo->LastFrame`.

This example saves the constant buffer of each object once per frame, however many draws the object has:

```ini
[PoolObjects]
pool_size = 32
pool_index_type = fifo
; Record update frames, and forget an object that was not drawn for more than 1 frame.
pool_expiration_timeout_frames = 1

[ShaderOverrideObject]
; Placeholder: the hash of the shader that draws the object.
hash = 0123456789abcdef
; Key of the object: the identity of its constant buffer.
local $object_id = @vs-cb1

if PoolObjects[$object_id]->LastFrame != FRAME_NUMBER
    PoolObjects[$object_id] = copy vs-cb1
endif
```

> With `pool_expiration_refresh_on_read = 1`, reading `LastFrame` is itself an update, so an element always returns the current frame.

### `Size`

When applied directly to a pool, `Size` returns the configured pool capacity. For a [filter pool](filter-pools.md) it returns the number of stored entries.

For `[PoolFoo]` with `pool_size = 4`:

```ini
; Returns 4.
$pool_size = PoolFoo->Size
```

For a [proxy](pool-operations.md#pool-reference) pool, the size of the pool it resolves to is returned.

> `PoolFoo[$index]->Size` is the [resource size](../resources/resource-metadata.md#size) of the element, not the pool size.
