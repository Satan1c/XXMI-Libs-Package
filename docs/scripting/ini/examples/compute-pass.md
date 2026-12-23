# Compute Pass

A custom compute shader writes 64 values into a buffer, and the character's draws read the buffer. The pass runs once per frame.

```ini
[ResourceRamp]
type = RWBuffer
format = R32_FLOAT
array = 64

[ResourceSavedTexture]

[CustomShaderRamp]
cs = ramp.hlsl
max_executions_per_frame = 1
; Bind the buffer as an unordered access view for the compute shader.
cs-u0 = ref ResourceRamp
Dispatch = 1, 1, 1
cs-u0 = null

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
Run = CustomShaderRamp
ResourceSavedTexture = ref ps-t5
ps-t5 = ref ResourceRamp
; After the draw, bind the game's resource again.
post ps-t5 = ref ResourceSavedTexture
```

The hashes and the slot `ps-t5` are placeholders. Replace them with the values from your own frame analysis.

The file `ramp.hlsl` is next to the INI file. It is a placeholder for your own compute shader:

```hlsl
RWBuffer<float> Ramp : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    Ramp[id.x] = id.x / 63.0f;
}
```

## How it works

* `[CustomShaderRamp]` declares the compute shader with the `cs` key. `max_executions_per_frame = 1` skips every run after the first one in a frame.
* `Dispatch` is inside `[CustomShaderRamp]`. The shader is bound only while its section runs, so a `Dispatch` after `Run = CustomShaderRamp` would use the game's compute shader.
* `[ResourceRamp]` declares a buffer of 64 floats. `type = RWBuffer` with a `format` matches `RWBuffer<float>` in the shader.
* `cs-u0 = ref ResourceRamp` binds the buffer to the unordered access slot `u0`. `cs-u0 = null` removes it before the draw reads the same buffer.
* `Dispatch = 1, 1, 1` runs one thread group. The group has 64 threads, and each thread writes one element.
* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `ps-t5 = ref ResourceRamp` binds the results for the draw. The pixel shader sees them only if it reads `t5`, for example after you replaced it with an edited version.

## Adapting it

* Change `Dispatch` to the number of thread groups that covers your data. Each group runs `numthreads` threads.
* Change `array` to the number of elements the shader writes.
* Bind input data inside `[CustomShaderRamp]`, for example `cs-t0 = ref ResourceInput`, and add `cs-t0 = null` after the `Dispatch` line.

## Related reference

* [Custom shader sections](../sections/custom-shader.md)
* [Draw and dispatch](../commands/draw.md)
* [Unordered access views](../../../graphics/dx11/unordered-access-views.md)
