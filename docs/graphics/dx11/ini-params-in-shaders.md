# IniParams in Shaders

The DLL makes the values of the INI `[Constants]` section readable from shaders, in a texture called `IniParams`.
A shader reads the values like any other texture, so a value can change a shader's output without a new shader file.

## Register

The register is set by `ini_params` in the `[Rendering]` section. The default is 120, which is `t120` in HLSL.

```ini
[Rendering]
ini_params = 120
```

A value of 128 or more is not accepted, shows `Option ini_params=<N> out of range`, and the DLL does not bind the texture.

A negative value such as `-1` turns `IniParams` off. The decompiled HLSL then has no `IniParams` line.

The texture has one texel for each row up to the highest one that the INI files use. When no INI file uses a row, no texture is bound. More than 256 rows shows the notice `<N> requested IniParams exceeds the recommended 256`. The texture is bound to all six shader stages.

## Declaring the texture

A replacement shader declares the texture with the same register:

```hlsl
Texture1D<float4> IniParams : register(t120);
```

The decompiled HLSL already includes this line.

## Reading a value

Each row of the texture holds four floats, in `x, y, z, w` order.
Read a row with `Load`. The second component of the coordinate is the mip level, which is 0.

```hlsl
Texture1D<float4> IniParams : register(t120);

float4 main(float4 pos : SV_Position) : SV_Target
{
    float strength = IniParams.Load(int2(0, 0)).x;
    return float4(strength, strength, strength, 1);
}
```

## Setting values from INI

Values are written with the indexed syntax described in [indexed IniParams](../../scripting/ini/expressions/ini-params.md).
This sets the first float of row 0 to the value of a global:

```ini
[Constants]
global $strength = 0.5
x0 = $strength
```

With the shader above, the value read is 0.5.
A `[CommandList]` section can assign the same row later in the frame.

## Game texture pinning

If the game binds its own resource at the `ini_params` register, the DLL replaces that binding with the IniParams texture.

## StereoParams

Nothing binds a `StereoParams` texture, and the decompiled HLSL does not declare one. Shaders made for older 3DMigoto builds declare it at `t125` and read zero.
In the game examples under `TestShaders/GameExamples`, the declaration is `Texture2D<float4> StereoParams : register(t125);`.
