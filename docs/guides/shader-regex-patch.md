# Shader Regex Patch

This guide patches shader assembly with a regular expression.
A `[ShaderRegex]` group runs on every shader of the listed shader models.
Use it to make the same small change in many shaders without a replacement file for each one.

## What you will build

A `[ShaderRegexGlow]` group that scales the output of pixel shaders by the `x0` value.
It patches each `ps_5_0` shader that ends by copying a register to `o0`.

## What you need

- The mod from [Getting Started](getting-started.md).
- A marked shader file from [Edit a Shader](edit-a-shader.md), to see the exact text of the instructions.
- Knowledge of PCRE2 regular expressions.

## Steps

### 1. Declare the group

```ini
[Constants]
x0 = 0.5

[ShaderRegexGlow]
shader_model = ps_5_0
temps = tmp1

[ShaderRegexGlow.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120
```

- `x0 = 0.5` sets the first float of the IniParams texture when the config loads.
- `shader_model` is required. It lists the shader models that the group applies to, with spaces between them.
- `temps` lists temporary registers that the group may use.
- `.InsertDeclarations` adds a declaration for `t120`, the register of IniParams in the sample `d3dx.ini`.

If your mod also has the `x0` line from [Toggles and Variants](toggles-and-variants.md), use `y0` here, and write `t120.yxzw` in place of `t120.xyzw` in step 3.

### 2. Write the pattern

The marked `_replace.txt` file has the assembly in a comment at the end.
Look for the last lines of the shader. This pattern matches a copy to `o0` followed by `ret`:

```ini
[ShaderRegexGlow.Pattern]
mov o0\.xyzw, (?P<colour>r\d+\.[xyzw]{4})\n
ret\n
```

- XXMI joins the lines of the section without line breaks. Write `\n` where the assembly has one.
- `(?P<colour>...)` stores the source register under the name `colour`.
- The pattern ignores case. `\.` matches a dot, and `{4}` means four components.

If your shader ends in another instruction, copy that instruction into the pattern and escape its special characters.

### 3. Write the replacement

```ini
[ShaderRegexGlow.Pattern.Replace]
ld_indexable(texture1d)(float,float,float,float) ${tmp1}.x, l(0, 0, 0, 0), t120.xyzw\n
mul o0.xyzw, ${colour}, ${tmp1}.xxxx\n
ret\n
```

- `ld_indexable` reads `x0` from IniParams into the temporary register `${tmp1}`.
- `mul` writes the stored register, multiplied by `x0`, to `o0`.
- `ret` ends the shader as before.

A pattern changes only its first match in each shader.
See [ShaderRegex](../scripting/ini/sections/shader-regex.md) for the full replacement syntax.

### 4. Check the result

XXMI does not patch a shader that it loads from `ShaderFixes`. Delete the marked files of the shaders you want to patch, and their `.bin` files if there are any.
Then start the game with `log_level = info` in `[Logging]`.
Objects drawn with a matching shader should be darker. Other passes can match too, so more than one thing can change.
To patch fewer shaders, add more lines of the marked assembly to the pattern.

If the group has an error, the log shows `Disabling entire shader regex group`.

The complete INI for this guide:

```ini
[Constants]
x0 = 0.5

[ShaderRegexGlow]
shader_model = ps_5_0
temps = tmp1

[ShaderRegexGlow.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120

[ShaderRegexGlow.Pattern]
mov o0\.xyzw, (?P<colour>r\d+\.[xyzw]{4})\n
ret\n

[ShaderRegexGlow.Pattern.Replace]
ld_indexable(texture1d)(float,float,float,float) ${tmp1}.x, l(0, 0, 0, 0), t120.xyzw\n
mul o0.xyzw, ${colour}, ${tmp1}.xxxx\n
ret\n
```

## Common mistakes

- **The group does nothing.** A subsection is invalid or its name is misspelled, which disables the whole group. Without a `.Pattern.Replace` section the pattern changes nothing.
- **The pattern has several lines but no `\n`.** The lines are joined without line breaks, so the pattern matches nothing.
- **The pattern does not match.** The spaces or the register names in the pattern differ from the marked assembly.
- **An A/B test shows old results.** Reload the config (`reload_config`) after each `[ShaderRegex]` edit. The shaders are patched again with the new settings, and cached results from another regex are not used. Set `disable_shader_regex_cache = 1` in `[Rendering]` to skip the cache.
- **The patch disappears after a shader reload.** `reload_fixes` alone removes ShaderRegex patches. Reload the config too.

## Reference

- [ShaderRegex](../scripting/ini/sections/shader-regex.md)
- [Shader fixes](../graphics/dx11/shader-fixes.md)
- [Rendering settings](../common/settings/rendering.md)
