# Track Objects with Pools

This guide stores one buffer per object in a pool and reads it back on the next frame.
The example keeps the previous frame's constant buffer for each object, which is the pattern in the [per-object state example](../scripting/ini/examples/per-object-state.md).

## What you will build

A `[PoolObjects]` pool with 32 elements.
A shader section stores the constant buffer `vs-cb1` of each object. On the next frame it binds the stored buffer to `vs-cb13`, where an edited vertex shader can read it.

The shader hash is a placeholder. Replace it with the hash of a vertex shader from your game.

## What you need

- The mod from [Getting Started](getting-started.md).
- A vertex shader that reads per-object data from `vs-cb1`. The marked file from [Edit a Shader](edit-a-shader.md) shows its constant buffers as `register(b1)` and so on.
- A game that keeps one constant buffer for each object. See [Common mistakes](#common-mistakes) for the other case.

## Steps

### 1. Declare the pool

```ini
[Constants]
global $object_id

[PoolObjects]
pool_size = 32
pool_index_type = fifo
pool_element_type_switch_reset = 0
pool_variable_default_value = -1
```

- `$object_id` holds the key of the current object.
- `pool_size` sets the number of elements.
- `pool_index_type = fifo` gives each key its own element. When all elements are used, a new key takes the oldest one.
- `pool_element_type_switch_reset = 0` lets an element keep a resource and a variable at the same time.
- `pool_variable_default_value = -1` is the value of a key that the pool does not hold yet.

### 2. Store and read the buffer

```ini
[ShaderOverrideObject]
hash = 5555eeee6666ffff
$object_id = @vs-cb1

if $PoolObjects[$object_id] == FRAME_NUMBER - 1
    vs-cb13 = ref PoolObjects[$object_id]
else
    vs-cb13 = ref vs-cb1
endif

post vs-cb13 = null
post PoolObjects[$object_id] = copy vs-cb1
post $PoolObjects[$object_id] = FRAME_NUMBER
```

- `$object_id = @vs-cb1` uses the identity of the bound buffer as the key.
- The `if` is true when the pool stored this object in the previous frame. It binds the stored buffer to `vs-cb13`.
- The `else` binds the current buffer for a new object, so the shader always has data to read.
- The `post` lines run after the draw. They unbind `vs-cb13`, store the current buffer and store the frame number.

The copy must run after the draw. `ref` binds the pool's own buffer, so an earlier copy would overwrite the data before the shader reads it.
If the game draws the same object twice in a frame, the second draw gets the current buffer.

### 3. Read the buffer in the shader

Mark the vertex shader and edit its `_replace.txt` file as in [Edit a Shader](edit-a-shader.md).
Copy the `cb1` declaration, give the copy new names and put it in register `b13`:

```hlsl
cbuffer PreviousObject : register(b13)
{
  float4 previousCb1[4];
}
```

Use the array size of the `cb1` declaration in your file. If the shader already uses `b13`, choose another free slot in both files.
The shader can then compare `previousCb1` with `cb1`, for example to find how far the object moved.

### 4. Reset the pool

```ini
[KeyResetObjects]
Key = F7
Run = CommandListReset

[CommandListReset]
PoolObjects[*] = null
$PoolObjects[*] = null
```

The reset clears every element. The next frame stores the objects again.

The complete INI for this guide:

```ini
[Constants]
global $object_id

[PoolObjects]
pool_size = 32
pool_index_type = fifo
pool_element_type_switch_reset = 0
pool_variable_default_value = -1

[ShaderOverrideObject]
hash = 5555eeee6666ffff
$object_id = @vs-cb1

if $PoolObjects[$object_id] == FRAME_NUMBER - 1
    vs-cb13 = ref PoolObjects[$object_id]
else
    vs-cb13 = ref vs-cb1
endif

post vs-cb13 = null
post PoolObjects[$object_id] = copy vs-cb1
post $PoolObjects[$object_id] = FRAME_NUMBER

[KeyResetObjects]
Key = F7
Run = CommandListReset

[CommandListReset]
PoolObjects[*] = null
$PoolObjects[*] = null
```

### 5. Check the result

Start the game with `log_level = info` and check that the log contains `[ShaderOverride\Mods\MyFirstMod\mod.ini\Object]`, the section name with its file path in front.
To see the buffers, add these lines to `[ShaderOverrideObject]`, after `endif`:

```ini
[ShaderOverrideObject]
hash = 5555eeee6666ffff
; the lines from step 2
Dump = dump_cb txt vs-cb1
Dump = dump_cb txt vs-cb13
```

Set `hunting = 1` in `[Hunting]`, reload the config and press `analyse_frame` (F8) while the object moves.
The two files of a draw should show different values. Remove the lines when you are done.

Press F7 to clear the pool.

## Common mistakes

- **The `if` never matches.** `$object_id` must have the same value on every frame for the same object.
- **All objects share one element.** The game uses one buffer for all objects, so `@vs-cb1` is always the same.
  If the game binds a different part of that buffer for each object, use `$object_id = vs-cb1->Offset`. See the [per-object state example](../scripting/ini/examples/per-object-state.md).
- **The stored buffer is empty.** `pool_element_type_switch_reset` is `1`, so assigning the variable clears the resource.
- **The pool loses objects.** The game draws more than 32 objects with this shader in one frame. Raise `pool_size`.

## Reference

- [Pool declaration](../scripting/ini/pools/declaration.md)
- [Pool indexing](../scripting/ini/pools/indexing.md)
- [Pool variables](../scripting/ini/pools/variables.md)
- [Per-object state example](../scripting/ini/examples/per-object-state.md)
