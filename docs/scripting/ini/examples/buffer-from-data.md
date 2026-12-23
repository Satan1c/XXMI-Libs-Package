# Buffer From Data

The mod needs a small lookup table in a shader, such as a palette or a set of weights. The table is written in the INI file with `data`, so no separate file is needed.

```ini
[ResourceLookup]
type = Buffer
; The first word is the format. The values follow as text.
data = R32_FLOAT 0.0 0.25 0.5 1.0

[ResourceSavedTexture]

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
ResourceSavedTexture = ref ps-t5
ps-t5 = ref ResourceLookup
; After the draw, bind the game's resource again.
post ps-t5 = ref ResourceSavedTexture
```

The hashes and the slot `ps-t5` are placeholders. Replace them with the values from your own frame analysis.

The pixel shader must read the table from `t5`. The game's shader does not know about it, so this needs an edited or custom shader:

```hlsl
Buffer<float> Lookup : register(t5);

float ReadWeight(uint index)
{
    return Lookup[index];
}
```

## How it works

* `type = Buffer` declares a buffer. `data` is accepted only for the types `Buffer`, `StructuredBuffer` and `RawBuffer`, and it cannot be combined with `filename`.
* `R32_FLOAT` is the first word of `data`, so it sets the format. The four values that follow are stored as 32-bit floats, in order. The number of values sets the buffer size.
* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `ps-t5 = ref ResourceLookup` binds the buffer to slot `t5` for the draw, so the shader reads it with `register(t5)`.
* `ResourceSavedTexture = ref ps-t5` keeps a reference to what the game had bound, and the `post` line binds it again after the draw.

## Adapting it

* Add more values after the format to make a longer table.
* Use a format with four channels, such as `R32G32B32A32_FLOAT`, for a table of colours. Each four values then make one element, and the shader declares `Buffer<float4>`.

## Related reference

* [Resource declaration](../resources/resource-declaration.md#initial-data)
* [Resource options](../resources/resource-options.md)
