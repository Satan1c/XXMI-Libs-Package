# Variables

Every pool element holds a variable in addition to its [resource](resources.md). Pool variables are regular INI variables that are looked up by pool index instead of by name.

No declaration is required beyond the `[Pool]` section itself:

```ini
[PoolFoo]
pool_size = 4
; Optional, 0 is the default.
pool_variable_default_value = 0
```

## Pool Variable Access

A pool variable is accessed with the `$` prefix and the element index in square brackets:

```ini
$PoolFoo[0]
$PoolFoo[$index]
$PoolFoo[$index + 1]
```

For `ring`, `fifo` and `spatial` pools, the bracket value is an INI expression evaluated at runtime. For `static` pools it must be a numeric literal, resolved at parse time. See [Pool Index Types](indexing.md). For `fifo` and `spatial` pools the bracket value is a key rather than an index:

```ini
$PoolFooFIFO[$object_id]
$PoolFooSpatial[$spatial_hash]
```

For `filter` pools it is a filter, and `->Match` picks the entry whose filter matches a resource. See [Filter Pools](filter-pools.md#variables):

```ini
$PoolFooFilter[Filter.Alice.Icon]
$PoolFooFilter->Match(ps-t0)
```

A pool variable can be used anywhere a global variable is accepted, including expressions, conditions, section options and as an argument to other pool indices:

```ini
$x = $PoolFoo[$index] * 2

if $PoolFoo[$index] > 0
    ; Do something
endif

x = $PoolFoo[$index]

```

One exception: a line in a `[Key]` or `[Preset]` section cannot set a pool variable. It is skipped with `Pool variables are not supported here: $...`.

### Reading an Unknown UID

When an unassigned UID is requested for a [FIFO-indexed](indexing.md#fifo-indexing) or [spatial](indexing.md#spatial-indexing) pool, `pool_variable_default_value` is returned and no element is allocated:

```ini
[Constants]
global $object_id = 1

[PoolFooFIFO]
pool_size = 4
pool_index_type = fifo
pool_variable_default_value = -1

[CommandListFoo]
if $PoolFooFIFO[$object_id] == -1
    ; $object_id is not tracked yet
endif
```

In a spatial pool, a cell within `pool_spatial_radius` of an assigned one counts as assigned. See [Lookup Misses](declaration.md#lookup-misses) to change this behavior.

## Binding Pool Variables to a Shader

Assign a whole variable pool to one fixed shader-resource slot:

```ini
cs-t2 = $PoolFoo
```

The value must be the pool name without an index, and the target must be a shader-resource (`t`) slot with no slot expression. In HLSL, declare `Buffer<float> PoolValues : register(t2);`.

The buffer is an `R32_FLOAT` typed buffer with one float per pool element, and it is recreated when the pool size or the device changes. Each execution uploads the values in physical index order. On FIFO and spatial pools, buffer indices refer to physical elements. Uninitialized variables use `pool_variable_default_value`. Binding expires elements that are past their timeout before it reads the values, and it does not refresh the timeout of the elements it reads.

A mistyped binding, such as a pool name that does not exist, a missing `$`, a slot expression like `ps-t[$i]` or a target that is not a `t` slot, has no message of its own. The log shows the generic `Unrecognised entry:` warning with the line, section and namespace, and the line has no effect.

If the upload fails, the slot is left unchanged and one of these warnings is logged with the line:

- `Invalid variable pool buffer size`
- `Failed to create variable pool buffer (hr=0x...)`
- `Failed to map variable pool buffer (hr=0x...)`

To bind a pool's resources across multiple shader slots, use explicit [pool and slot ranges](../resources/slot-indexing.md#pool-ranges).

## Pool Variable Assignment

Pool variables are assigned like global variables. The right-hand side is an expression:

```ini
$PoolFoo[$index] = 1
$PoolFoo[$index] = $PoolFoo[$index] + 1
$PoolFoo[$index] = $PoolBar[$index] * $scale
```

[Compound assignment](../expressions/operators.md#compound-assignment-operators) works on a single element, e.g. `$PoolFoo[$index] += 1`. It is rejected on `$PoolFoo[*]` and on ranges.

For `fifo` and `spatial` pools, assigning a new key allocates an element, which evicts another key when the pool is full. See [FIFO Indexing → Assignment](indexing.md#assignment).

The [`Store`](../commands/state.md#store) command writes its result to a pool variable the same way, which keeps a read-back value per object instead of in a single global:

```ini
Store = $PoolFoo[$object_id], vs-cb1, 4
```

`Store` and [`store_async`](../commands/state.md#store_async) also take a [range](#variable-ranges) and fill it with consecutive values.

> Assignment to a pool variable resets the resource of the same element unless `pool_element_type_switch_reset = 0` is set. See [Element Types](declaration.md#element-types).

## Full Range Operations

`$PoolFoo[*]` addresses the variables of **all** pool elements at once. It is only valid as an assignment target.

### Set All Variables

```ini
$PoolFoo[*] = 0
$PoolFoo[*] = $var + 1
```

The expression is evaluated once, and the result is assigned to every element by its direct index, regardless of the pool's index type. For `fifo` and `spatial` pools, keys are not affected.

Like a single assignment, this switches every element to the variable type, so with the default `pool_element_type_switch_reset = 1` the resources of the pool are set to `null`.

`$PoolFoo = 0` without an index does the same, except on a [filter pool](filter-pools.md), where it is rejected.

### Reset All Variables

```ini
$PoolFoo[*] = null
```

Resets every pool variable to `pool_variable_default_value` and leaves the resources of the pool untouched. Use `PoolFoo[*] = null` to reset those. `null` on one element or on a range, e.g. `$PoolFoo[$index] = null`, writes the default value like any other assignment, so with the default `pool_element_type_switch_reset = 1` it also sets the resources of those elements to `null`. See [Pool Resource Ranges](resources.md#pool-resource-ranges).

## Variable Ranges

`$PoolFoo[$first:$last]` addresses the variables of the elements from `$first` to `$last`, both included. Both bounds are required and can be expressions. Apart from the right-hand side of a range copy and the destination of [`Store`](../commands/state.md#store) and [`store_async`](../commands/state.md#store_async), it is only valid as an assignment target.

### Set a Range

```ini
$PoolFoo[0:3] = 0
$PoolFoo[$first:$last] = $var + 1
```

The expression is evaluated once, before the range is resolved, and the result is assigned to every element of the range.

### Copy a Range

```ini
$PoolFoo[0:3] = $PoolBar[4:7]
; Overlapping ranges are copied correctly.
$PoolFoo[1:4] = $PoolFoo[0:3]
; param[208] gets $PoolFoo[0], param[209] gets $PoolFoo[1], and so on.
param[208:223] = $PoolFoo[0:15]
```

The target can also be an [IniParam range](../expressions/ini-params.md), where each `param` index is one float. The opposite direction, `$PoolFoo[0:3] = param[0:3]`, is an error.

Both ranges must have the same size, otherwise the warning `Pool range sizes differ (<target size> vs <source size>)` is logged and nothing is copied. The source is read as a whole: the value is a single range, not a part of a larger expression, so `$PoolFoo[0:3] = $PoolBar[0:3] * 2` is an error. A range in any other form logs:

```text
A pool variable range is only allowed as `$PoolA[a:b] = $PoolB[c:d]`, `param[a:b] = $PoolB[c:d]`, `x[a:b] = $PoolB[c:d]` or `$PoolA[a:b] = expression`, with both bounds: <line>
```

Inside an expression, the message ends with the range, and the section and line follow on the next log lines.

### Indexing

Bounds are direct element indices, regardless of the pool's index type, and wrap like a single index (`-1` is the last element). A range is invalid when it is larger than the pool, when `$first` is greater than `$last`, or when a bound is not a number or has a magnitude above 16777216. An invalid range logs `Range [first:last] is invalid (limit N)`, where `N` is the pool size, and nothing is changed. A range copy that wraps onto itself within one pool is skipped with the warning `Pool range wraps onto itself, skipping the copy`.

For `fifo` and `spatial` pools, values are copied by element: keys are not affected and no element is evicted. Writing to an element refreshes its expiration. Like a single assignment, this switches every element of the range to the variable type, so with the default `pool_element_type_switch_reset = 1` their resources are set to `null`.

Resource ranges are separate, see [Pool Resource Ranges](resources.md#pool-resource-ranges).

## Static Pools

For [static pools](indexing.md#static-indexing), the index must be a numeric literal and the variable is resolved at parse time, so no index is evaluated at runtime:

```ini
[PoolFooStatic]
pool_size = 4
pool_index_type = static

[CommandListFoo]
$PoolFooStatic[0] = $PoolFooStatic[0] + 1
; Wraps to element 3.
$PoolFooStatic[-1] = 0
```

## Persistence

Set `pool_persist_variables = 1` to save the pool's variables to `d3dx_user.ini`, like `persist` global variables. Persistence is only available for `ring` pools:

```ini
[Constants]
global $active = 0

[PoolSettings]
pool_size = 8
pool_persist_variables = 1

[KeyToggle]
key = F5
Run = CommandListToggle

[CommandListToggle]
; Saved across game restarts.
$PoolSettings[$active] = 1 - $PoolSettings[$active]
```

Only elements that have been initialized are saved. With the default `pool_lazy_initialization = 1`, a variable that has never been accessed is not written to the file. Set `pool_lazy_initialization = 0` to always save every element. If `pool_size` gets smaller, the saved values of the removed elements are not loaded into other elements. A reset is saved too, so the old value does not come back after a restart.

## Examples

### Minimal Example

Count presses of a key in element 0 of a pool:

```ini
[PoolCounter]
pool_size = 2

[KeyCount]
key = F6
Run = CommandListCount

[CommandListCount]
; Element 0 starts at pool_variable_default_value (0).
$PoolCounter[0] = $PoolCounter[0] + 1
```

Each press runs the command list, which adds 1 to element 0. Element 1 is not used.

### Per-Object Counter

Count how many times each object was drawn this frame, using a `fifo` pool keyed by the identity of the per-object constant buffer:

```ini
[PoolDrawCount]
pool_size = 64
pool_index_type = fifo
; Start every count again each frame.
pool_expiration_timeout_frames = 0

[TextureOverrideObject]
hash = 12345678
; Identity of the per-object constant buffer.
local $object_id = @vs-cb1
$PoolDrawCount[$object_id] = $PoolDrawCount[$object_id] + 1
if $PoolDrawCount[$object_id] == 1
    ; First draw call of this object in the current frame
endif
```

Each object gets its own counter. With `pool_expiration_timeout_frames = 0` every element expires at the first access to the pool in the next frame, so every count starts again at `pool_variable_default_value` each frame.

### Pairing Variables With Resources

Store a resource and a related value in the same element, for example the frame a resource was captured in. `[Present]` adds 1 to `$frame` each frame.

```ini
[Constants]
global $frame = 0

[Present]
$frame = $frame + 1

[PoolHistory]
pool_size = 2
pool_variable_default_value = -1
; Keep both the resource and the variable.
pool_element_type_switch_reset = 0

; Runs [TextureOverrideCSU0] for this compute shader.
[ShaderOverrideHistory]
hash = 0123456789abcdef
CheckTextureOverride = cs-u0

[TextureOverrideCSU0]
hash = 12345678
handling = skip
; Run the game's dispatch, then capture its output.
Draw = from_caller
PoolHistory[$frame] = copy cs-u0
$PoolHistory[$frame] = $frame

[CommandListUseHistory]
if $PoolHistory[$frame - 1] == $frame - 1
    ; Previous frame result is available.
    cs-t0 = ref PoolHistory[$frame - 1]
endif
```

See [Per-Object State](../examples/per-object-state.md) for a complete example.
