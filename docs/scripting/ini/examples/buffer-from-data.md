# Buffer From Data

The mod needs a small lookup table in a shader, such as a palette or a set of weights. The table is written in the INI file with `data`, so no separate file is needed.

```ini
[ResourceLookup]
type = Buffer
; The first token is the format. The values follow as text.
data = R32_FLOAT 0.0 0.25 0.5 1.0

[TextureOverrideCharacter]
hash = 12345678
ps-t5 = ref ResourceLookup
```

The hash is a placeholder. Replace it with the hash of your character's texture.

The shader reads the table from `t5`:

```hlsl
Buffer<float> Lookup : register(t5);

float4 ReadWeight(uint index)
{
    return Lookup[index];
}
```

## How it works

* `type = Buffer` declares a buffer. `data` is only accepted for buffers, and it cannot be combined with `filename`.
* `R32_FLOAT` is the first token of `data`, so it sets the format. The four values that follow are stored as 32-bit floats, in order.
* `ps-t5 = ref ResourceLookup` binds the buffer to slot `t5` for the draw, so the shader reads it with `register(t5)`.

## Adapting it

* Add more values after the format token to make a longer table. The table holds the values in the order they are written.

## Related reference

* [Resource declaration](../resources/resource-declaration.md)
* [Resource options](../resources/resource-options.md)
