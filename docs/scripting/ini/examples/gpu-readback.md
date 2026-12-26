# GPU Readback

The distance from the camera to a character is stored in a constant buffer, and the INI script needs it on the CPU side to choose a vertex buffer variant. The [`Store`](../commands/state.md#store) command reads one 32-bit value from a GPU resource into an INI variable or a [pool variable](../pools/variables.md).

> **`Store` is very expensive** unless the buffer is [cached in RAM](#reading-without-a-stall). A readback makes the CPU wait until the GPU has finished all queued work and copied the value back. A `Store` on every draw call, or even once per frame for several objects, will ruin the frame rate. Use it as a last resort, and always put it behind a condition that is rarely true.

```ini
[Constants]
global $distance = 0

[ResourceSavedVB]

[ResourceBodyHighPoly]
type = Buffer
stride = 40
filename = body_high.buf

[ResourceBodyLowPoly]
type = Buffer
stride = 40
filename = body_low.buf

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
; The value is the 32-bit value number 4 (byte 16) of the window bound to vs-cb1.
if FRAME_NUMBER % 30 == 0
    Store = $distance, vs-cb1, vs-cb1->Offset / 4 + 4
endif

ResourceSavedVB = ref vb0
if $distance < 10
    vb0 = ref ResourceBodyHighPoly
else
    vb0 = ref ResourceBodyLowPoly
endif
; After the draw, bind the game's vertex buffer again.
post vb0 = ref ResourceSavedVB
```

The hashes, the slot, the index and the stride are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* The third argument of `Store` is the index of a 32-bit value, not a byte offset. Index `4` is the fifth value, which starts at byte 16.
* The index counts from the start of the whole buffer, not from the window that the game bound. [`vs-cb1->Offset`](../resources/resource-metadata.md#offset) is the start of the window in bytes, so `vs-cb1->Offset / 4` turns it into an index. The offset is `0` when the game binds the whole buffer.
* The value is read as a `float`. An integer in the buffer comes back as its raw bit pattern, not as its number, so use `Store` for values that are floats.
* An index past the end of the buffer or a failed readback stores `0`. If nothing is bound in the slot, the variable keeps its value.
* To read several neighbouring values, store them into a [pool range](../pools/variables.md#variable-ranges) with one line. It waits for the GPU once, not once per value.
* `FRAME_NUMBER % 30 == 0` limits the readback to one frame in 30. `$distance` keeps its value between reads. Every matching draw in that frame does its own readback.
* The `if` block picks the vertex buffer, and the `post` line binds the game's buffer again after the draw.

## Reading on a Change

Another way is to read the value once, and again only when the game binds a different buffer:

```ini
[Constants]
global $distance = 0
global $last_cb = 0

[TextureOverrideCharacter]
hash = 12345678
if @vs-cb1 != $last_cb
    $last_cb = @vs-cb1
    Store = $distance, vs-cb1, vs-cb1->Offset / 4 + 4
endif
```

[`@vs-cb1`](../resources/resource-metadata.md#resource-identity-) is the identity of the bound buffer, and it is cheap to read. This check does not notice new values that the game writes into the same buffer.

## Reading Without a Stall

A buffer type listed in `cache_resource_data` is kept in RAM when the game writes it through a `Map` that discards the old contents or reads and writes. `Store` then reads the value from that copy instead of the GPU. See [Resource data cache](../../../graphics/dx11/resource-data-cache.md):

```ini
[Rendering]
cache_resource_data = constant_buffer
```

While a copy is held, `Store` does not stall, so the conditions above are not needed for that buffer. The cache does not help with buffers that the GPU writes or that the game updates with `UpdateSubresource`. Each such write drops the copy, and `Store` reads from the GPU again.

If the value may be a few frames old, [`store_async`](../commands/state.md#store_async) reads any buffer from the GPU without a stall, and one line can read many values. `store_async` does nothing on a deferred context.

## Storing Into a Pool Variable

The destination can be a pool variable, which keeps one value per object instead of a single global. The first draw of each object reads the value, and later draws reuse it:

```ini
[Constants]
global $object_id = 0

[PoolObjects]
pool_size = 32
pool_index_type = fifo
; -1 marks an object that was not read yet.
pool_variable_default_value = -1

[TextureOverrideCharacter]
hash = 12345678
$object_id = @vs-cb1
if $PoolObjects[$object_id] == -1
    Store = $PoolObjects[$object_id], vs-cb1, vs-cb1->Offset / 4 + 4
endif
```

## Reading Computed Results

`Store` also reads from custom resources, so it can fetch a result that a custom compute shader calculated:

```ini
[Constants]
global $height = 0
global $width = 0

[ResourceResult]
type = RWBuffer
format = R32_FLOAT
array = 4

[CustomShaderMeasure]
cs = measure.hlsl
cs-u0 = ref ResourceResult
Dispatch = 1, 1, 1
cs-u0 = null

[CommandListMeasure]
Run = CustomShaderMeasure
Store = $height, ResourceResult, 0
Store = $width, ResourceResult, 1
```

`measure.hlsl` stands for your own compute shader. Each `Store` is a separate readback and a separate stall, also when both read the same buffer. With a `[PoolSize]` section that sets `pool_size = 2`, `Store = $PoolSize[0:1], ResourceResult, 0` reads both values with one stall. Read only the values you need, and run `CommandListMeasure` rarely. To read such a result every frame, use [`store_async`](../commands/state.md#store_async).

## Alternatives

Before you use `Store`, check whether the decision can be made without a readback:

* [Resource metadata](../resources/resource-metadata.md) such as `->Size`, `->Stride`, `->Format` or the `@` identity does not read from the GPU, and often separates the same cases.
* A custom shader can branch on the value itself, so the choice is made on the GPU.
* [`->HashRegion`](../resources/resource-metadata.md#hashregionbyte_offset-byte_size) tells whether data changed, for the buffer types listed in `cache_resource_data`. It does not stall while a copy is held.

## Adapting it

* Change `4` to the index of your value: its byte offset in the window, divided by 4.
* Raise `30` to read less often.

## Related reference

* [Store](../commands/state.md#store)
* [store_async](../commands/state.md#store_async)
* [Pool variables](../pools/variables.md)
* [Resource metadata](../resources/resource-metadata.md)
