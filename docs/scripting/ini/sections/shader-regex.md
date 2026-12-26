# ShaderRegex

Rewrites the disassembly of a shader with a PCRE2 pattern and a replacement, then assembles the result. A shader regex group is one main section with optional subsections for the pattern and the replacement.

A shader is checked at the first draw or dispatch that uses it, and again after a config reload. A shader that is replaced by a file in `ShaderFixes` is not checked.

## Layout

The group name is the section name. It cannot contain a dot, because a dot starts the subsection name: `[ShaderRegexFoo.Bar]` is the unknown subsection `Bar` of `ShaderRegexFoo` and disables that group, or logs `Missing section` when there is no such group. Only a namespace can contain dots. Section and subsection names match in any letter case. The subsections are:

| Section | Required | Effect |
| --- | --- | --- |
| `[ShaderRegexName]` | Yes | Keys below, and command lines. |
| `[ShaderRegexName.Pattern]` | No | Text to find in the disassembly. Without it, the group matches every shader with a matching `shader_model`. |
| `[ShaderRegexName.Pattern.Replace]` | No | Text that replaces the first match. Needs `Pattern`. |
| `[ShaderRegexName.InsertDeclarations]` | No | Declaration lines added to the shader. Used only with `Pattern`. |

A `Replace` section without `Pattern` disables the group. So does any invalid subsection. The parser logs `Disabling entire shader regex group`. A group is never applied in part. A subsection without its main section logs `Missing section`.

## Keys

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `shader_model` | Shader models with spaces between them, such as `ps_5_0`. Letter case does not matter. | None | Shader models the group applies to. Required. An unknown name logs `Unknown shader model in shader_model=...`, and never matches. |
| `temps` | Space-separated names | None | Names for temporary registers used in the replacement. Names are case-sensitive. See [Temps](#temps). |
| `filter_index` | Number | Not set | Filter index set on the `ShaderOverride` of each matched shader. The [shader operands](../expressions/shader-operands.md) read it. A `filter_index` in the shader's own `[ShaderOverride]` section is kept. If several groups match, the first group in name order that sets one is used. |

Command lines in the main section run for each shader the group matches, after the commands of the shader's own `[ShaderOverride]` section.

Groups are applied in the order of their section names. Each group searches the text that the groups before it have already changed.

## Pattern

The lines of `Pattern` are joined with no separator. Write `\n` where a line break must match. The lines are raw disassembly text, not `key = value` pairs.

The INI line rules still apply:

- Spaces and tabs at both ends of a line are removed, so write `\s` or `[ ]` for a space there.
- Blank lines and lines that start with `;` are skipped.
- A line that starts with `[` starts a new section, so write `\[` or `(?:[...])`.
- A line with nothing after its first `=` is dropped with `No value found`.

The pattern is a PCRE2 regular expression, compiled with the caseless and multiline options. Letter case is ignored, and `^` and `$` match at the start and end of each line. An invalid pattern disables the group.

A named group, `(?P<name>...)`, cannot use the same name as an entry in `temps`. The group is rejected if it does.

## Replacement

The lines of `Pattern.Replace` are joined the same way as `Pattern`. The text replaces the first match in the shader. Only the first match changes, even if the pattern matches more than once.

| Syntax | Inserts |
| --- | --- |
| `${0}` | The whole match. |
| `${1}` | The text of group 1. |
| `${name}` | The text of a named group. |
| `${temp}` | The register of a name in `temps`. |
| `\n` | A line break. |
| `$$` | A `$` sign. |

A backslash starts an escape, so write `\\` for one. An unknown name logs `regex replace error` for each shader, and the group does not change it.

Only the replacement is substituted. Temp names are not replaced inside the pattern.

## Temps

`temps` lists names for temporary registers. Each name becomes a register when the replacement is applied:

- Names are sorted by character code, so `tmp10` comes before `tmp2`.
- The first name gets the first register after the shader's declared temps (`dcl_temps`). For example, with `dcl_temps 4` and `temps = tmp1 tmp2`, `tmp1` is `r4` and `tmp2` is `r5`.
- A patched shader has `dcl_temps` raised by the number of names, so the new registers are declared.

Use `$tmp1` or `${tmp1}` in `Pattern.Replace`. The whole name must match, so `$tmp1` does not touch `$tmp10`. Use `${tmp1}` when a letter, digit or `_` follows.

## Declarations

Each line of `InsertDeclarations` is a declaration. The lines are inserted after the last `dcl_` line of the shader, and skipped if the shader already has them. Declarations are added only when every pattern matches, and they are added even when there is no replacement.

Example line from the bundled `d3dx.ini`:

```ini
dcl_resource_texture2d (float,float,float,float) t125
```

## Match and error behaviour

- **Match:** the group applies to the shader. Command lines run, and the replacement is applied if the group has one.
- **No match:** the group does not apply to that shader. After a reload, a shader that no group changes any more gets its original code back.
- **Error:** a PCRE2 error stops the group for that shader. The error is logged, and the result is not cached.
- **Assembly failure:** if the patched text cannot be assembled, the shader stays unpatched. If the assembler rejects single lines, it logs a notice for each, drops them and uses the rest of the patched shader. Neither result is cached.

## Cache

Results are stored in the shader cache when shader caching is on and `disable_shader_regex_cache` is off. The cache stores a hash of the name and lines of every `[ShaderRegex...]` section and of the `[Rendering]` keys `disassemble_undecipherable_custom_data` and `patch_assembly_cb_offsets`. A change to any of them makes the stored results stale.

| Setting | Section | Default | Effect |
| --- | --- | --- | --- |
| `disable_shader_regex_cache` | `[Rendering]` | `false` | Regex results are neither read from nor written to the cache, so each shader is matched again. |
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
