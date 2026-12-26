# Resource Options

## `max_copies_per_frame`

Limits how many times per frame a custom resource can be assigned with `copy` or `ref`. Further assignments to that resource are skipped until the next frame. Use it for a copy that is too expensive to repeat.

The count belongs to the destination resource, so every command that writes to it shares one limit. For a pool, each element has its own count, also in a range copy. Assigning `null` does not count. The default is `0`, which is no limit. [`reset_per_frame_limits = ResourceTexture`](../commands/run.md#reset-per-frame-limits) sets the count back to zero.

```ini
[ResourceTexture]
max_copies_per_frame = 1
```

## `color_space`

Controls the color space used when loading a texture resource.

By default, the texture's color space is determined by the texture format and/or metadata. 

[`force_detect_color_space = 1`](../../../common/settings/system.md) loads a PNG with an sRGB chunk as sRGB.

`color_space` allows to explicitly override that behavior:
* `sRGB` — force the texture to be loaded as an sRGB texture.
* `Linear` — force the texture to be loaded as a linear texture.

```ini
[ResourceTexture]
filename = Texture.dds
color_space = sRGB
```

## `uav_counter`

Sets the hidden counter of an append or consume buffer whenever the resource is bound to a UAV slot.

```ini
[ResourceAppendBuffer]
uav_counter = 0
```

The value is passed as the slot's `pUAVInitialCounts` entry. Unset, it stays `-1`, which leaves the current count alone, as before this key existed. Any other negative value is rejected with a warning. Single-slot binds and ranges read it the same way:

```ini
cs-u0 = ref ResourceAppendBuffer
cs-u[0:3] = ref PoolAppendBuffers[0:3]
```

Being declared on the resource, the count applies to every bind, so it cannot be varied per draw call. A bind skipped by `unless_null` does not apply it.

D3D11 only honours the counter for views created with `D3D11_BUFFER_UAV_FLAG_APPEND` or `D3D11_BUFFER_UAV_FLAG_COUNTER`, and ignores it for any other view. The fork never creates such a view: the buffer views it creates carry the RAW flag or no flag. So the key reaches only a view the game created that this resource is holding, such as one captured with `ResourceFoo = ref cs-u0` and bound again elsewhere.
