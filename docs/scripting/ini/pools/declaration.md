# Declaring Pools

Pools are declared using a dedicated `[Pool]`-type section. Each pool section must have a unique name, such as `[PoolFoo]`.

```ini
[PoolFoo]
pool_size = 4
pool_index_type = ring
```

Every element of a pool can hold a [resource](resources.md), a [variable](variables.md) or a [sound](sounds.md), or [several of them](#element-types). No separate declaration is needed: `PoolFoo[$index]` accesses the resource or sound of an element, `$PoolFoo[$index]` accesses its variable.

## Pool Options

All pool options start with the `pool_` prefix. Any other option in a `[Pool]` section is treated as a `[Resource]` option of the pool's [template resource](resources.md#template-resource).

| Option | Values | Default | Limit | Description |
| --- | --- | --- | --- | --- |
| `pool_size` | Integer | `1` | `1` to `65536`. Below `1` the pool is not created. Above `65536` it is clamped with a warning. | Number of elements in the pool. See [Pool Size](#pool-size). |
| `pool_index_type` | `ring`, `static`, `fifo`, `spatial` or `filter` | `ring` | `filter` forces `pool_size` to `1` and disables expiration. | Element lookup strategy. See [Pool Index Types](#pool-index-types). |
| `pool_lazy_initialization` | `0` or `1` | `1` | None. | Initialize elements on first access instead of at parse time. See [Element Initialization](#element-initialization). |
| `pool_allocate_slot_on_missing` | `0` or `1` | `0` | `fifo` and `spatial` only. | Allocate a slot when an unknown key is **read**. See [Lookup Misses](#lookup-misses). |
| `pool_spatial_radius` | Integer | `1` | `spatial` only. Minimum `1`, smaller values are clamped to `1` with a warning, whatever the index type. | Reuse an existing slot within this many grid cells. See [Spatial](#spatial). |
| `pool_expiration_timeout_frames` | Integer | `-1` | A negative value disables expiration. Filter pools warn and ignore values of `0` or more. | Expire elements that were not updated for more than N frames. See [Element Expiration](#element-expiration). |
| `pool_expiration_reset_elements` | `0` or `1` | `1` | No effect without expiration or on filter pools. | Reset expired elements to their default values. |
| `pool_expiration_refresh_on_read` | `0` or `1` | `0` | No effect without expiration or on filter pools. | Reading an element also postpones its expiration. |
| `pool_element_type_switch_reset` | `0` or `1` | `1` | None. | Reset an element when it switches between resource, variable and sound. With `0`, a slot that goes to a new key can still hold what the old key left. See [Element Types](#element-types). |
| `pool_variable_default_value` | Float | `0` | None. | Initial and reset value of pool variables. See [Variables](#variables). |
| `pool_persist_variables` | `0` or `1` | `0` | `ring` only. Other index types warn and disable it. | Save pool variables to `d3dx_user.ini`. See [Variables](#variables). |

Reloading the config destroys and recreates every pool: resources, keys, update frames, proxies and `copy_desc` changes are lost. Only the variables of a pool with [`pool_persist_variables = 1`](variables.md#persistence) are restored.

## Pool Size

Specifies the number of elements that the pool can contain. The default is `1`. The largest accepted value is `65536`; a larger value is clamped to it with a warning.

Use `pool_size = X`:
```ini
[PoolFoo]
; Increase the maximum pool size to 4.
pool_size = 4
```

A pool with `pool_size` below `1` is not created, so any reference to it fails to parse.

## Element Initialization

By default, pool elements are initialized on first read/write access. In a `static` pool, the elements named by a line are initialized at parse time.

To force immediate initialization, set `pool_lazy_initialization = 0`:

```ini
[PoolFoo]
; Initialize all elements at parse time.
pool_lazy_initialization = 0
```

Each element then gets its own custom resource and variable in RAM while the INI is parsed, even if no line uses it.

Initialization covers both the resource and the variable of an element. With lazy initialization, an element's resource is initialized on the first resource access (`PoolFoo[$index]`), and its variable on the first variable access (`$PoolFoo[$index]`).

## Pool Index Types

The index type controls how the value in square brackets is mapped to a pool element. `ring` and `static` treat it as an element index, `fifo` and `spatial` treat it as a key.

### Ring

Provides array-like access with support for negative indices and index wrapping.

Use `pool_index_type = ring`:

```ini
[PoolFoo]
; Index -1 maps to index 3, while index 4 wraps to index 0.
pool_size = 4
pool_index_type = ring
```

> Pool **defaults** to `ring` index, so `pool_index_type = ring` can be omitted.

See [Ring Indexing](indexing.md#ring-indexing) for more details.

### Static

Same as `ring`, but the index must be a numeric literal and is resolved once at parse time.

Use `pool_index_type = static`:

```ini
[PoolFoo]
pool_size = 4
pool_index_type = static

[CommandListFoo]
; OK, resolved at parse time.
PoolFoo[2] = ref vs-cb0
; OK, wraps to index 3.
$PoolFoo[-1] = 1
; Syntax error: expression is not a numeric literal.
PoolFoo[$i] = ref vs-cb0
```

No index is evaluated at runtime, except through a [pool reference](pool-operations.md#pool-reference). Accessing a static pool element costs slightly more than accessing a regular `[Resource]` or global variable, because each access takes the [pool's lock](threads.md) once.

See [Static Indexing](indexing.md#static-indexing) for more details.

### FIFO

Provides map-like access with floating-point keys and evicts the oldest element when the pool is full.

Use `pool_index_type = fifo`:

```ini
[PoolFoo]
; When a fifth element is inserted, the oldest element is evicted.
pool_size = 4
pool_index_type = fifo
```

See [FIFO Indexing](indexing.md#fifo-indexing) for more details.

### Spatial

Provides map-like access keyed by world position. Lookups resolve to the element whose position is closest to the requested one, as long as it is within `pool_spatial_radius` grid cells.

Use `pool_index_type = spatial`:

```ini
[PoolFoo]
pool_size = 16
pool_index_type = spatial
; Reuse an element within 2 cells of the requested position.
pool_spatial_radius = 2
```

`pool_spatial_radius` is specified in grid cells at a reference frame rate of 120 FPS and is scaled with the frame time and rounded up to whole cells, so the allowed movement per frame stays roughly the same at any FPS. Values below `1` are clamped to `1`.

See [Spatial Indexing](indexing.md#spatial-indexing) for more details.

### Filter

Keys are filters, and `PoolIcons->Match(x)` returns the stored resource whose filter matches `x`. `$PoolIcons->Match(x)` returns the stored variable.

```ini
[PoolIcons]
pool_index_type = filter
```

See [Filter Pools](filter-pools.md) for more details. `pool_size` is forced to `1`, and the expiration options do not apply.

## Lookup Misses

Applies to `fifo` and `spatial` pools.

By default, reading a key that is not assigned to any element does not modify the pool. The read returns the [template resource](resources.md#template-resource) or the [default variable value](#variables) instead:

```ini
[Constants]
global $unknown_uid = 7

[PoolFooFIFO]
pool_size = 4
pool_index_type = fifo
pool_variable_default_value = -1

[CommandListFoo]
; Returns -1, nothing is allocated.
local $x = $PoolFooFIFO[$unknown_uid]
; Allocates an element for $unknown_uid.
$PoolFooFIFO[$unknown_uid] = 5
```

Set `pool_allocate_slot_on_missing = 1` to allocate an element on read as well. When the pool is full, another key is evicted, exactly as on assignment:

```ini
[PoolFooFIFO]
pool_size = 4
pool_index_type = fifo
pool_allocate_slot_on_missing = 1

[CommandListFoo]
; Returns 0 while the slot was never used, and $unknown_uid now owns an element.
local $x = $PoolFooFIFO[$unknown_uid]
```

A read that takes a slot from another key resets the element first, unless `pool_element_type_switch_reset = 0`. With `0`, the read returns what the old key left. A slot freed by expiration is reset only with `pool_expiration_reset_elements = 1` (default). The read is not an update, so the element keeps the update frame of the old key, unless `pool_expiration_refresh_on_read = 1`.

## Element Expiration

Elements can be configured to expire when they are not updated for a number of frames.

Use `pool_expiration_timeout_frames = N`:

```ini
[PoolFoo]
pool_size = 8
pool_index_type = fifo
; Expire elements not updated for more than 2 frames.
pool_expiration_timeout_frames = 2
```

Every element remembers the frame of its last update. An element expires once it has not been updated for more than `N` frames. Expired elements are processed on the first access to the pool in a frame, before the access itself is resolved.

Assignments count as updates:

```ini
; Update
PoolFoo[$id] = ref vs-cb0
; Update
$PoolFoo[$id] = 1
; Update of elements 0-3
PoolFoo[0:3] = ref ps-t[0:3]
```

Reads do not count as updates unless `pool_expiration_refresh_on_read = 1` is set:

```ini
; Read
vs-cb0 = ref PoolFoo[$id]
; Read
$x = $PoolFoo[$id]
; Read
$index = PoolFoo[$id]->Index
```

When an element expires:

* For `fifo` and `spatial` pools, its key is forgotten and the element behaves like it was never assigned. This happens whatever the reset setting.
* With `pool_expiration_reset_elements = 1` (default), the element is reset: its resource becomes `null`, its sound link is removed and its variable is set to `pool_variable_default_value`.
* With `pool_expiration_reset_elements = 0`, the element keeps its resource, variable and sound until it is assigned again.

> `pool_expiration_timeout_frames = 0` keeps an element only for the frame it was updated in: it expires at the first access to the pool in the next frame, even if it is assigned every frame.

> A negative timeout, such as the default `-1`, disables expiration.

What renews an element depends on the index type. In each case the element expires more than `N` frames after its last update:

| `pool_index_type` | Updated by an assignment to |
| ----------------- | --------------------------- |
| `ring`            | Any index that maps to the element, e.g. `PoolFoo[$i]` |
| `static`          | Any literal index that maps to the element, e.g. `PoolFoo[0]` |
| `fifo`            | The key of the element |
| `spatial`         | The cell of the element, or a cell close enough to reuse it |

An assignment is an update each time it runs. Loading the config is not an update by itself, but the assignments it runs are: lines in `[Constants]` and the saved values of a `pool_persist_variables = 1` pool. An element without an update does not expire, unless `PoolFoo = null` [cleared the pool](pool-operations.md#pool-reset). After `copy_desc`, elements that hold something can also expire without an update. Assigning an expired element makes it valid again, and its timeout starts over.

```ini
[PoolFoo]
pool_size = 4
pool_index_type = static
pool_expiration_timeout_frames = 2

[TextureOverrideFoo]
; Placeholder: the hash of the texture to match.
hash = 01234567
; Element 0 stays valid while this runs at least once every 2 frames.
PoolFoo[0] = ref this
```

> In a `static` pool, reading a single element, e.g. `ps-t0 = ref PoolFoo[0]`, does not process expired elements unless `pool_expiration_refresh_on_read = 1` is set. They are processed on the next assignment, `->LastFrame` read, range access or `$PoolFoo` binding. To check an element before reading it, use `PoolFoo[0]->LastFrame`.

## Element Types

Each pool element has a resource, a variable and a link to a [sound](sounds.md). By default, they are not meant to be used together: assigning one type resets the others.

With `pool_element_type_switch_reset = 1` (default):

```ini
; Element 0 holds a resource.
PoolFoo[0] = ref ResourceFoo
; Element 0 switches to a variable, its resource is set to null.
$PoolFoo[0] = 1
; Element 0 switches back to a resource, its variable is reset to pool_variable_default_value.
PoolFoo[0] = ref ResourceBar
; Element 0 switches to a sound, its resource is set to null.
PoolFoo[0] = SoundFoo
```

If the INI assigns both types to the same element, the last line sets its first type.

Set `pool_element_type_switch_reset = 0` to let the resource, the variable and the sound of an element coexist:

```ini
[PoolFoo]
pool_size = 4
pool_element_type_switch_reset = 0

[ResourceFoo]
filename = Foo.dds

[CommandListFoo]
; Element 0 holds a resource...
PoolFoo[0] = ref ResourceFoo
; ...and a variable, both are kept.
$PoolFoo[0] = 1
```

In such an element `PoolFoo[0] = null` clears the resource and the sound. `PoolFoo[1] = PoolFoo[0]` copies the sound if element 0 holds one, and the resource otherwise.

A new key can take a slot that still holds the data of the old key. Assign the resource and the variable together for a new key.

A variable read does not switch the element type: reading `$PoolFoo[0]` while element 0 holds a resource leaves the resource in place and returns `pool_variable_default_value`. With `pool_element_type_switch_reset = 0` it returns the value last assigned to the variable.

## Default Element Values

### Resources

Resource-type pool elements use an internal **template resource** for their configuration and initial data. Any `[Resource]` section options specified in the `[Pool]` section override the template defaults.

```ini
[PoolFoo]
pool_size = 4

type = Buffer
data = "Hello World!"
```

See [Template Resource](resources.md#template-resource) for more details.

### Variables

Variable-type pool elements are initialized to `pool_variable_default_value` (default `0`):

```ini
[PoolFoo]
pool_size = 4
; Every $PoolFoo[$index] starts at -1.
pool_variable_default_value = -1
```

The same value is used whenever a variable is reset: by assigning `null` to one element, a range or `[*]`, by an [element type switch](#element-types), by [expiration](#element-expiration) or when a `fifo` / `spatial` [lookup misses](#lookup-misses).

Set `pool_persist_variables = 1` to save pool variables to `d3dx_user.ini` like `persist` global variables:

```ini
[PoolFoo]
pool_size = 4
pool_persist_variables = 1
```

Persistence is only supported for `ring` pools. Only elements that have been initialized are saved, so with lazy initialization a variable that was never accessed is not written to `d3dx_user.ini`. A reset is saved too, so the old value does not come back after a restart.

See [Variables](variables.md) for more details.
