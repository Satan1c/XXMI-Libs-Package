# GPU Readback

The distance from the camera to a character is stored in a constant buffer, and the INI script needs it on the CPU side to choose a vertex buffer variant. The [`Store`](../commands/README.md#store) command reads a value from a GPU resource into an INI variable or a pool variable.

A readback makes the CPU wait until the GPU has finished the queued work and copied the value back. Run `Store` rarely, not on every draw. The first version below reads on every draw, which is the pattern to avoid:

```ini
[Constants]
global $distance = 0

[TextureOverrideCharacter]
hash = 12345678
; Reads the 32-bit value at offset 4 of the visible vs-cb1 region.
Store = $distance, vs-cb1, 4

if $distance < 10
    vb0 = ref ResourceBodyHighPoly
else
    vb0 = ref ResourceBodyLowPoly
endif
```

The third argument is the offset of the value in the source. Check the offset unit in the [Store](../commands/README.md#store) reference before reusing this example.

## Reading Sparingly

When the value changes rarely, read it on a schedule:

```ini
[TextureOverrideCharacter]
hash = 12345678
if FRAME_NUMBER % 30 == 0
    Store = $distance, vs-cb1, 4
endif
```

This reads once every 30 frames. The stored value stays in `$distance` between reads.

## Reading From a Computed Result

`Store` also reads from custom resources, so a custom compute shader can compute a value and the INI script can read it back:

```ini
[ResourceResult]
type = RWBuffer
format = R32_FLOAT
array = 4

[CustomShaderMeasure]
cs = measure.hlsl

[CommandListMeasure]
cs-u0 = ref ResourceResult
Run = CustomShaderMeasure
cs-u0 = null

Store = $height, ResourceResult, 0
Store = $width, ResourceResult, 1
```

Each `Store` is a separate readback. To read several values with one stall, write them into one structured buffer and read the elements from it.

## Reading Without a Stall

When the buffer type is listed in `cache_resource_data`, the game writes to it through a path the mod can cache. With the cache on, `Store` can read the value from the RAM copy instead of waiting for the GPU:

```ini
[Rendering]
cache_resource_data = constant_buffer
```

The cache only helps for the buffer types that it lists. Keep the rarely-run pattern above for the other buffers.

## Adapting it

* Change the offset to the value that the shader writes. The offset counts from the start of the visible region.
* Use `$PoolObjects[$object_id]` as the destination to keep one value per object. See [Per-object state](per-object-state.md).

## Related reference

* [Commands](../commands/README.md)
* [Pool variables](../pools/variables.md)
* [Resource metadata](../resources/resource-metadata.md)
