# ShaderRegex

Rewrites the disassembly of a shader with a PCRE2 pattern and a replacement, then assembles the result. A shader regex group is one main section with optional subsections for the pattern and the replacement.

## Layout

The group name is the section name. The subsections are:

| Section | Required | Effect |
| --- | --- | --- |
| `[ShaderRegexName]` | Yes | Keys below, and command lines. |
| `[ShaderRegexName.Pattern]` | No | Text to find in the disassembly. Without it, the group matches every shader with a matching `shader_model`. |
| `[ShaderRegexName.Pattern.Replace]` | No | Text that replaces the first match. Needs `Pattern`. |
| `[ShaderRegexName.InsertDeclarations]` | No | Declaration lines added to the shader. Used only with `Pattern`. |

A `Replace` section without `Pattern` disables the group. So does any invalid subsection. The parser logs `Disabling entire shader regex group`. A group is never applied in part.

## Keys

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `shader_model` | Shader models, space-separated, such as `ps_5_0` | None | Shader models the group applies to. Required. |
| `temps` | Space-separated names | None | Names for temporary registers used in the replacement. See [Temps](#temps). |
| `filter_index` | Number | Not set | Filter index set on the `ShaderOverride` of each matched shader. The [shader operands](../expressions/shader-operands.md) read it. |

Command lines in the main section run for each shader the group matches.

## Pattern

The lines of `Pattern` are joined with no separator. Write `\n` where a line break must match. The lines are raw disassembly text, not `key = value` pairs.

The pattern is a PCRE2 regular expression, compiled with the caseless and multiline options. Letter case is ignored, and `^` and `$` match at the start and end of each line. An invalid pattern disables the group. Use only ASCII characters in the pattern, the replacement and the declarations.

A named group, `(?P<name>...)`, cannot use the same name as an entry in `temps`. The group is rejected if it does.

## Replacement

The lines of `Pattern.Replace` are joined the same way as `Pattern`. The text replaces the first match in the shader. Only the first match changes, even if the pattern matches more than once.

| Syntax | Inserts |
| --- | --- |
| `${0}` | The whole match. |
| `${name}` | The text of a named group. |
| `${temp}` | The register of a name in `temps`. |
| `\n` | A line break. |

Only the replacement is substituted. Temp names are not replaced inside the pattern.

## Temps

`temps` lists names for temporary registers. Each name becomes a register when the replacement is applied:

- Names are sorted alphabetically.
- The first name gets the first register after the shader's declared temps (`dcl_temps`). For example, with `dcl_temps 4` and `temps = tmp1 tmp2`, `tmp1` is `r4` and `tmp2` is `r5`.
- A patched shader has `dcl_temps` raised by the number of names, so the new registers are declared.

Use `$tmp1` or `${tmp1}` in `Pattern.Replace`.

## Declarations

Each line of `InsertDeclarations` is a declaration. The lines are inserted after the last `dcl_` line of the shader, and skipped if the shader already has them. Declarations are added only when every pattern matches, and they are added even when there is no replacement.

Example line from the bundled `d3dx.ini`:

```ini
dcl_resource_texture2d (float,float,float,float) t125
```

## Match and error behaviour

- **Match:** the group applies to the shader. Command lines run, and the replacement is applied if the group has one.
- **No match:** the group does not apply to that shader.
- **Error:** a PCRE2 error stops the group for that shader. The error is logged, and the result is not cached.
- **Assembly failure:** if the patched text does not assemble, the shader stays unpatched and is not cached.

## Cache

Results are stored in the shader cache when shader caching is on and `disable_shader_regex_cache` is off. The cache stores a hash of every `[ShaderRegex...]` section line and of the shader patch state. A change to any of them makes the stored results stale.

| Setting | Section | Default | Effect |
| --- | --- | --- | --- |
| `disable_shader_regex_cache` | `[Rendering]` | `false` | Cached regex results are not used, so each shader is matched again. |
| `async_shader_regex` | `[Rendering]` | `false` | Matching runs on a background job. The game's shader is used until the patched one is ready. |

See [ShaderRegex cache](../../../graphics/dx11/shader-regex-cache.md), [Async loading](../../../graphics/dx11/async-loading.md) and [Rendering settings](../../../common/settings/rendering.md).

## Examples

Minimal: replace the first `ret` with a red output followed by `ret`.

```ini
[ShaderRegexRed]
shader_model = ps_5_0

[ShaderRegexRed.Pattern]
ret\n

[ShaderRegexRed.Pattern.Replace]
mov o0.xyzw, l(1.0, 0.0, 0.0, 1.0)\n
ret\n
```

- `shader_model = ps_5_0` limits the group to pixel shaders.
- `ret\n` matches the first `ret` line.
- The replacement writes red to `o0`, the first output register, and then puts `ret` back.

Realistic: scale the output colour by the `x0` IniParam, read from the IniParams texture. The [Shader Regex Patch](../../../guides/shader-regex-patch.md) guide builds the same patch step by step.

```ini
[Constants]
x0 = 0.5

[ShaderRegexScaleByX]
shader_model = ps_5_0
temps = tmp1

[ShaderRegexScaleByX.InsertDeclarations]
dcl_resource_texture1d (float,float,float,float) t120

[ShaderRegexScaleByX.Pattern]
mov o0\.xyzw, (?P<colour>r\d+\.[xyzw]{4})\n
ret\n

[ShaderRegexScaleByX.Pattern.Replace]
ld_indexable(texture1d)(float,float,float,float) ${tmp1}.x, l(0, 0, 0, 0), t120.xyzw\n
mul o0.xyzw, ${colour}, ${tmp1}.xxxx\n
ret\n
```

- `[Constants] x0 = 0.5` sets the `x0` IniParam to 0.5 when the config loads.
- `dcl_resource_texture1d` declares `t120`, the IniParams texture. The register follows `ini_params` in `[Rendering]` (default 120). IniParams is bound to that register for every shader stage.
- The pattern matches a copy to `o0` with a `ret` right after it. The `colour` group stores the source register.
- `ld_indexable` reads texel 0 of `t120`. Its `.x` component holds the `x0` IniParam, and the result goes to `tmp1`.
- `mul` writes the stored register, multiplied by `x0`, to `o0`. It replaces the `mov`, because a shader model 5 shader cannot read an output register such as `o0`.
- `ret` ends the shader as before.

`temps = tmp1` gives the group one temp register. With `dcl_temps 2` in the shader, `tmp1` is `r2`.

The pattern matches only a shader that copies a register to `o0` right before a `ret`. In a shader with several such places, only the first one changes.
