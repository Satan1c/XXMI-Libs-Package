# Toggles and Variants

This guide adds a key that cycles a value through three steps.
A pixel shader reads the value through IniParams and uses it to pick a tint.

## What you will build

A key that cycles `$tint` through `0`, `1` and `2`.
The pixel shader `2222bbbb3333cccc` reads the value and multiplies its output by a colour for that step.

The shader hash is a placeholder. Replace it with the hash from your game.

## What you need

- The mod from [Getting Started](getting-started.md).
- The marked shader file from [Edit a Shader](edit-a-shader.md).

## Steps

### 1. Declare the variable and the IniParam

Declare `$tint` and copy it into `x0`, the first float of the IniParams texture:

```ini
[Constants]
global $tint = 0

[Present]
x0 = $tint
```

`[Constants]` runs only when the config loads. `[Present]` runs once per frame, so `x0` follows each key press.
Shaders read `x0` through the `IniParams` texture.
See [IniParams in shaders](../graphics/dx11/ini-params-in-shaders.md).

### 2. Add the cycle key

```ini
[KeyCycleTint]
Key = x
Back = c
type = cycle
$tint = 0, 1, 2
```

- `type = cycle` steps through the comma-separated values on each press.
- `Back = c` steps back one value. Only cycle sections accept `Back`.
- `wrap` is `true` by default, so the value returns to `0` after `2`.

### 3. Read the value in the shader

Open your marked shader file, `2222bbbb3333cccc-ps_replace.txt`.
The marked file already declares `IniParams`, so do not declare it again.
Add these lines before the last `return;` in `main()`:

```hlsl
float tintStep = IniParams.Load(int2(0, 0)).x;
float3 tint = (tintStep < 0.5) ? float3(1, 1, 1)
            : (tintStep < 1.5) ? float3(1, 0.5, 0.5)
                               : float3(0.5, 0.5, 1);
o0.xyz *= tint;
```

`o0` is the first output of the shader, usually the colour.
The rest of the file stays as the marking wrote it.

### 4. Check the result

Press F10 with hunting enabled. In the sample `d3dx.ini` it is both `reload_config` and `reload_fixes`.
Press X. The object should turn red, then blue, then return to its own colour.
Press C to step back.

The complete INI for this guide:

```ini
[Constants]
global $tint = 0

[Present]
x0 = $tint

[KeyCycleTint]
Key = x
Back = c
type = cycle
$tint = 0, 1, 2
```

## Common mistakes

- **The shader always uses the same colour.** `x0 = $tint` is missing from `[Present]`, or another mod also writes `x0`.
- **The shader fails to compile.** `IniParams` is declared twice, or the shader has no output named `o0`.
- **Pressing X does nothing.** The key section name does not start with `Key`, or another section uses the same key.
- **The log says that `$tint` is unknown.** `[Constants]` does not declare it with `global`.

## Reference

- [Key bindings](../common/key-bindings.md)
- [IniParams in shaders](../graphics/dx11/ini-params-in-shaders.md)
- [Constants and Present](../scripting/ini/sections/constants-and-present.md)
- [Shader fixes](../graphics/dx11/shader-fixes.md)
