# Resource Options

## `max_copies_per_frame`

Limits how many times per frame a custom resource can be assigned with `copy` or `ref`. Further assignments to that resource are skipped until the next frame. Use it for a copy that is too expensive to repeat.

The count belongs to the destination resource, so every command that writes to it shares one limit. Assigning `null` does not count. The default is `0`, which is no limit.

```ini
[ResourceTexture]
max_copies_per_frame = 1
```

## `color_space`

Controls the color space used when loading a texture resource.

By default, the texture's color space is determined by the texture format and/or metadata. 

`color_space` allows to explicitly override that behavior:
* `sRGB` — force the texture to be loaded as an sRGB texture.
* `Linear` — force the texture to be loaded as a linear texture.

```ini
[ResourceTexture]
filename = Texture.dds
color_space = sRGB
```
