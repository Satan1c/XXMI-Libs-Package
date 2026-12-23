# Compute Pass

A custom compute shader runs over a block of data and writes its results into a buffer. The mod runs the shader once per draw of a character, then the buffer holds the results for later use.

```ini
[CustomShaderBlur]
cs = blur.hlsl

[ResourceBlurOut]
type = RWBuffer
format = R32_FLOAT
array = 64

[TextureOverrideSource]
hash = 12345678
Run = CommandListBlur

[CommandListBlur]
; Bind the buffer as an unordered access view for the compute shader.
cs-u0 = ref ResourceBlurOut
Run = CustomShaderBlur
dispatch = 1, 1, 1
cs-u0 = null
```

The file `blur.hlsl` is read from the mod folder. The shader is a placeholder for your own compute shader:

```hlsl
RWBuffer<float> BlurOut : register(u0);

[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    BlurOut[id.x] = 0.0f;
}
```

## How it works

* `[CustomShaderBlur]` declares the compute shader with the `cs` key.
* `[ResourceBlurOut]` declares a buffer of 64 floats. `RWBuffer` and `format` make it writable by the shader.
* `cs-u0 = ref ResourceBlurOut` binds the buffer to the unordered access slot `u0` while the shader runs. `cs-u0 = null` removes it afterwards.
* `Run = CustomShaderBlur` runs the shader, and `dispatch = 1, 1, 1` sets the number of thread groups.

The shader in this example writes zeros. Replace the body with your own code.

## Adapting it

* Change `dispatch` to the number of thread groups that covers your data. Each group runs `numthreads` threads.
* Change `array` to the number of elements the shader writes.

## Related reference

* [Custom shader sections](../sections/custom-shader.md)
* [Draw command](../commands/draw.md)
* [Unordered access views](../../../graphics/dx11/unordered-access-views.md)
