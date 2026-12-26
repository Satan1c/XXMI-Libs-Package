# Custom Shader Pass

This guide draws an object a second time with a custom pixel shader.
The custom shader is declared in INI, so it needs no marked shader file.

## What you will build

A `[CustomShaderGlow]` section that loads `glow.hlsl`, adds its colour on top of the render target, and runs after each draw of one shader.

The shader hash is a placeholder. Replace it with the hash from your game.

## What you need

- The mod from [Getting Started](getting-started.md).
- A text editor.

## Steps

### 1. Write the pixel shader

Create `Mods/MyFirstMod/glow.hlsl`:

```hlsl
float4 main() : SV_Target
{
    return float4(0.2, 0.1, 0.0, 1.0);
}
```

The `ps` file is looked up next to the `.ini` file that declares the section.
The shader has no inputs, so it works with any vertex shader. It returns a constant colour.

### 2. Declare the custom shader

```ini
[CustomShaderGlow]
ps = glow.hlsl
blend = ADD ONE ONE
alpha = ADD ONE ONE
depth_enable = false
cull = NONE
Draw = from_caller
```

- `ps` compiles the file for the pixel stage. A compile failure makes the whole section do nothing.
- `blend = ADD ONE ONE` adds the shader's colour to the render target.
- `alpha` uses the same rule for the alpha channel.
- `depth_enable = false` turns off the depth test, so the colour also shows where another object covers this one.
- `cull = NONE` turns off back-face culling.
- `Draw = from_caller` repeats the game's draw with these settings. Without a draw command the section draws nothing, and a section without any command also gives a warning.

The section keeps the game's vertex shader, buffers and render targets, because it does not set them.
After the section, XXMI restores the shaders, the blend, depth and rasterizer states, the viewports and the render targets, and the compute slots that the section wrote.
It does not restore textures or buffers of the other stages. If you bind one in the section, for example `ps-t100`, add `post ps-t100 = null`.

See [custom shader](../scripting/ini/sections/custom-shader.md) for the other keys.

### 3. Run it from a shader section

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
post Run = CustomShaderGlow
```

`post Run = CustomShaderGlow` runs the section after each draw with the shader.
Without `post` it runs before the draw, and the game then draws over the glow.
The complete INI for this guide:

```ini
[CustomShaderGlow]
ps = glow.hlsl
blend = ADD ONE ONE
alpha = ADD ONE ONE
depth_enable = false
cull = NONE
Draw = from_caller

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
post Run = CustomShaderGlow
```

### 4. Check the result

Reload the config with `reload_config` (F10 in the sample `d3dx.ini`), or restart the game.
The draws of the shader should look brighter. The log shows `[customshader\mods\myfirstmod\mod.ini\glow]` when XXMI reads the section.
If the pass does nothing, check the log for a compile error on `glow.hlsl`.

## Common mistakes

- **Nothing changes.** The `post Run` line or `Draw = from_caller` is missing, or the hash does not match the draw.
- **The whole section does nothing.** `glow.hlsl` does not compile. The section is skipped on a compile error.
- **The scene is too bright or flat.** `blend` adds too much. Use a smaller colour or a different factor.

## Reference

- [CustomShader](../scripting/ini/sections/custom-shader.md)
- [Run](../scripting/ini/commands/run.md)
- [ShaderOverride](../scripting/ini/sections/shader-override.md)
