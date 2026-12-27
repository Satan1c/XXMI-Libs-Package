# Resources

## Template Resource

For resource-type elements, the pool uses an internal **template resource** to initialize each element. By default, the template uses the same option defaults as a `[Resource]` section with no options specified.

When a pool is parsed:

1. An internal **template resource** is created.
2. It stores all resource options and (optional) initial data.
3. Individual pool resources are instantiated from this template when first used.

To override template defaults, specify any `[Resource]` section options directly in the `[Pool]` section:

```ini
[PoolFoo]
pool_size = 4

type = Buffer
data = "Hello World!"
```

Every resource created within the pool inherits the template configuration and initial data.

## Pool Resource Access

A pool element resource is accessed using its element index in square brackets.

The element index is evaluated as an INI expression at runtime (a literal index of a `static` pool is resolved at parse time):

```ini
PoolFoo[0]
PoolFoo[$index]
PoolFoo[$index + 1]
```

### Reading an Unknown UID

When an unassigned UID is requested from a [`fifo`](indexing.md#fifo-indexing) or [`spatial`](indexing.md#spatial-indexing) pool, the **template resource** is returned, unless `pool_allocate_slot_on_missing = 1` is set.

## Pool Resource Assignment

Pool element resources support assignment in the same way as resources declared in a `[Resource]` section.

Both copy types are supported:

```ini
; Reference Copy (cheap).
PoolFoo[$index] = ref ResourceText
; Full Copy (expensive).
PoolFoo[$index] = copy ResourceText
```

> `ref` performs a reference copy by pointing to the underlying D3D resource, while `copy` creates a full copy of the underlying resource.

The other [copy options](../commands/copy.md#options), such as `unless_null`, also work on pool elements. Only [filter pools](filter-pools.md#storing) reject them.

> Assignment to a pool resource resets the variable of the same element unless `pool_element_type_switch_reset = 0` is set. See [Element Types](declaration.md#element-types).

## Pool Resource Ranges

A pool range is only valid opposite a slot range or another pool range. To reset resources, use [`PoolFoo[*] = null`](#full-range-operations) or one line per element.

### Slot Ranges

A range of pool elements can be bound to, or fetched from, a range of pipeline slots with a single operation:

```ini
ps-t[0:3] = ref PoolFoo[0:3]
PoolFoo[0:3] = ref ps-t[0:3]
```

Pool range bounds are always element indices that wrap like [Ring](indexing.md#ring-indexing) indices, whatever the pool's index type. On a `fifo` or `spatial` pool a range addresses the physical elements directly and bypasses key lookup, like the [full range operations](variables.md#full-range-operations) do.

See [Slot Indexing → Slot Ranges](../resources/slot-indexing.md#slot-ranges) for details.

### Pool to Pool Ranges

A range of pool elements can also be copied to a range of elements of the same or another pool. Both copy types are supported, and `copy` is the default:

```ini
; Full copy (expensive)
PoolFoo[0:3] = copy PoolBar[0:3]
; Same as above
PoolFoo[0:3] = PoolBar[0:3]
; Reference copy (cheap)
PoolFoo[0:3] = ref PoolBar[0:3]
; Skip elements whose source is null
PoolFoo[0:3] = ref PoolBar[4:7] unless_null
```

An element whose source is still being loaded from its file is skipped, and the destination keeps its contents.

See [Slot Indexing → Pool Ranges](../resources/slot-indexing.md#pool-ranges) for details.

### Full Range Operations

`PoolFoo[*]` addresses the resources of **all** pool elements at once. It is only valid as an assignment target:

```ini
; Set every pool resource to null.
PoolFoo[*] = null
; Reference the same resource from every element.
PoolFoo[*] = ref ResourceFoo
; Copy the bound texture into every element (expensive).
PoolFoo[*] = copy ps-t0
```

After `PoolFoo[*] = null`, no element gives the data of the pool's template until it is assigned or the config is reloaded. `PoolFoo[0] = null` before the first read of the element, or a type switch, still lets the template's data load later. An unknown key of a `fifo` or `spatial` pool still returns the template resource.

`PoolFoo = ResourceFoo` without `[*]` does the same. Without a copy type it is a `copy`.

`PoolFoo[*] = null` also removes the [sounds](sounds.md) of the pool. Variables are left untouched, use `$PoolFoo[*] = null` to reset those. See [Variables → Full Range Operations](variables.md#full-range-operations).

## Pool Resource Usage

Pool element resource can be used anywhere a custom resource is accepted.

```ini
PoolFoo[$index] = copy cs-t0
vs-t0 = ref PoolFoo[$index]
```

Creating or initializing a pool element does not immediately instantiate its underlying D3D resource.

Like resources declared in a [Resource] section, a pool resource is instantiated only when first used.

As a result, initialized pool elements do not consume VRAM until their underlying resources are required at runtime, such as when bound to a pipeline slot.
