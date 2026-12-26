# Pool Indexing

Pool indexing strategy controls how pool elements are accessed and assigned.

| `pool_index_type` | Bracket value        | Lookup                                                          |
| ----------------- | -------------------- | --------------------------------------------------------------- |
| `ring`            | Element index        | Wraps around the pool size, evaluated at runtime                |
| `static`          | Element index        | Wraps around the pool size, resolved at parse time              |
| `fifo`            | Key (UID)            | Same key returns the same element, oldest is evicted when full  |
| `spatial`         | Key (spatial hash)   | Nearest element within `pool_spatial_radius`, FIFO when missing |
| `filter`          | Filter               | Entry whose filter matches, see [Filter Pools](filter-pools.md) |

The same strategy is used for both [resources](resources.md) and [variables](variables.md) of a pool.

## Eviction and Expiration

| `pool_index_type` | When a new element is needed           | Expiration                                  |
| ----------------- | -------------------------------------- | ------------------------------------------- |
| `ring`            | No eviction: the index picks the element | Applies. With `pool_expiration_reset_elements = 1` (default) the element is reset |
| `static`          | No eviction, as `ring`                 | Applies, as `ring`                          |
| `fifo`            | A free slot first. Otherwise the slot with the oldest assignment is evicted | Applies. The key is forgotten, and the element is reset with `pool_expiration_reset_elements = 1` (default) |
| `spatial`         | Nearest key within the radius is reused, else an empty slot, else the next slot in rotation is evicted | Applies. The key is forgotten, and the element is reset with `pool_expiration_reset_elements = 1` (default) |
| `filter`          | Not applicable: entries are keyed by filter | Not applicable, the expiration options do not apply |

See [Element Expiration](declaration.md#element-expiration) for the timing rules.

## Ring indexing

Ring indexing treats the pool as a circular array.

### Negative indices

Negative indices wrap from the end of the pool.

For a pool of size 4:

| Expression    | Pool Index |
| ------------- | ---------- |
| `PoolFoo[-1]` | `3`        |
| `PoolFoo[-2]` | `2`        |
| `PoolFoo[-3]` | `1`        |
| `PoolFoo[-4]` | `0`        |

### Overflow

Indices automatically wrap around the pool size.

For a pool of size 4:

| Expression   | Pool Index |
| ------------ | ---------- |
| `PoolFoo[0]` | `0`        |
| `PoolFoo[1]` | `1`        |
| `PoolFoo[2]` | `2`        |
| `PoolFoo[3]` | `3`        |
| `PoolFoo[4]` | `0`        |
| `PoolFoo[5]` | `1`        |
| `PoolFoo[8]` | `0`        |

This allows continuous cyclic access without manual modulo operations.

Fractional indices are truncated toward zero: `1.9` addresses element 1 and `-0.5` element 0. `NaN` addresses element 0.

### Example

A ring pool with a realistic use is in [Pool-Based Tracker](../examples/pool-based-tracker.md). It keeps the `cs-u0` results of the last two frames in a `pool_size = 2` ring pool, indexed by a frame counter.

## Static indexing

Static indexing resolves elements exactly like Ring indexing, but at parse time instead of at runtime.

The value inside brackets must be a numeric literal:

```ini
; OK
PoolFooStatic[0]
; OK, wraps to the last element
PoolFooStatic[-1]
; OK, wraps around the pool size
$PoolFooStatic[5]
; Syntax error
PoolFooStatic[$i]
```

Since the element is known when the line is parsed, it is accessed directly with no per-run index evaluation. Only when the pool is a proxy, the element of the referenced pool is looked up at run time, and the index wraps around the size of that pool. Use a static pool when the indices are fixed and the pool is accessed in hot command lists.

> [Full range operations](variables.md#full-range-operations) and [pool ranges](../resources/slot-indexing.md#pool-ranges) accept expressions on static pools, since they do not resolve a single element.

### Example

A fixed pair of texture layers, where each layer always holds the same resource:

```ini
[PoolLayers]
pool_size = 2
pool_index_type = static

[ResourceDiffuse]
filename = Diffuse.dds

[ResourceNormal]
filename = Normal.dds

[CommandListSetupLayers]
; Layer 0 always holds the diffuse texture.
PoolLayers[0] = ref ResourceDiffuse
; Layer 1 always holds the normal map.
PoolLayers[1] = ref ResourceNormal

[CommandListBindLayers]
ps-t0 = ref PoolLayers[0]
ps-t1 = ref PoolLayers[1]
```

Both indices are literals, so each line resolves its element when the ini is parsed. `PoolLayers[$i]` would be a syntax error.

## FIFO indexing

Unlike Ring mode, the value inside brackets is treated as a user-defined key (UID), rather than a direct pool index.

Any expression can be used as a UID. Keys are compared as exact 32-bit floats, so `0` and `-0` are different keys:

```ini
PoolFooFIFO[123]
PoolFooFIFO[-987.654]
PoolFooFIFO[$object_id]
```

The same UID always resolves to the same pool element until its assignment slot is recycled.

### Read Access

When new UID is accessed:

1. If UID is found, returns previously assigned element.
2. If UID is not found, returns default element value (for resource, it's resource template, for variable, it's `pool_variable_default_value`).

A read of an unknown UID does not allocate an element unless `pool_allocate_slot_on_missing = 1` is set. See [Lookup Misses](declaration.md#lookup-misses) for details.

### Assignment

When assignment happens for UID:

1. If UID already exists, assignment re-uses previously assigned element slot.
2. If UID is new, assignment uses a free slot: one that was never used, or one whose element has expired.
3. If no slot is free, the UID with the oldest assignment is evicted and its element is overwritten. With `pool_element_type_switch_reset = 0` only the assigned kind is overwritten: assigning the variable of a new UID leaves the resource of the evicted one.

### Recycling

For a pool of size 2, initial assignments:

```ini
PoolFooFIFO[1.0] = ref Resource10
PoolFooFIFO[2.0] = ref Resource20
```

produce:

| UID   | Resource   | Element Index |  
| ----- | ---------- | ------------- |
| `1.0` | Resource10 | `0`           |
| `2.0` | Resource20 | `1`           |

Subsequent lookups return the same assignments:

```ini
; Element 0, which holds Resource10.
PoolFooFIFO[1.0]
; Element 1, which holds Resource20.
PoolFooFIFO[2.0]
```

Assigning another UID:

```ini
PoolFooFIFO[3.0] = ref Resource30
```

overwrites the oldest slot assignment:

| UID   | Resource   | Element Index |  
| ----- | ---------- | ------------- |
| `3.0` | Resource30 | `0`           |
| `2.0` | Resource20 | `1`           |

UID `1.0` is no longer mapped.

## Spatial indexing

Spatial indexing is a FIFO map keyed by world position. It is meant for tracking objects that have no stable identifier but move only a little between frames.

The value inside brackets must be a **spatial hash**: a world position quantized into a 4096×256×4096 grid of cells (X, Y, Z) and packed into a single value. Spatial hashes are produced by the [`->SpatialHash(...)`](../resources/resource-metadata.md#spatialhashx-y-z-cell_size) resource attribute:

```ini
$hash = vs-cb1->SpatialHash(12, 13, 14, 0.5)
PoolFooSpatial[$hash] = ref vs-cb1
```

### Lookup

When a spatial hash is accessed:

1. If an element is assigned to the exact same cell, it is returned.
2. Otherwise, the assigned element closest to the requested cell is returned, if it is within `pool_spatial_radius` cells. On read and on assignment, the element is re-keyed to the requested cell, so it keeps following the object.
3. Otherwise, the lookup misses. On assignment (or with `pool_allocate_slot_on_missing = 1`), the first unassigned element is allocated. When there is none, the next element in rotation is evicted. On read, the default element value is returned.

Distance between cells is the Chebyshev distance: the largest difference along any axis, so a diagonal neighbor is as close as an axis-aligned one.

### Radius Scaling

`pool_spatial_radius` is defined for a 120 FPS reference frame and is scaled by the frame time and rounded up to whole cells, so an object moving at constant speed is allowed the same displacement per frame regardless of FPS:

| FPS   | `pool_spatial_radius = 1` | `pool_spatial_radius = 2` |
| ----- | ------------------------- | ------------------------- |
| `240` | `1` cell                  | `1` cell                  |
| `120` | `1` cell                  | `2` cells                 |
| `60`  | `2` cells                 | `4` cells                 |
| `30`  | `4` cells                 | `8` cells                 |

Combine spatial indexing with [element expiration](declaration.md#element-expiration) to free up elements of objects that left the scene.

### Example

Track a moving object that has no stable ID. Its X, Y and Z are the floats at offsets 12, 13 and 14 of the per-object constant buffer `vs-cb1`:

```ini
[PoolObjects]
pool_size = 32
pool_index_type = spatial
pool_spatial_radius = 2
pool_expiration_timeout_frames = 60

[TextureOverrideObject]
hash = 12345678
local $hash = vs-cb1->SpatialHash(12, 13, 14, 0.5)
PoolObjects[$hash] = ref vs-cb1
```

Each draw looks up the cell of the object's position. While the object stays within `pool_spatial_radius` cells of its element, the same element is reused and moves to the new cell. An element that is not updated for more than 60 frames expires and is reset, which frees it for reuse.
