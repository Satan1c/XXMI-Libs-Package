# Expressions

Expressions are a fundamental part of INI syntax. **XXMI DLL** extends the expression system with additional operators and access to runtime resource metadata.

- [Operators](operators.md) - additional operators, including bitwise, bitshift and compound assignment operators
- [Functions](functions.md) — HLSL-style mathematical, bitwise, and procedural functions
- [Operands](operands.md) - core values, command list state, scissor keywords, resource filter values and `effective_dpi`
- [Shader Operands](shader-operands.md) - the `filter_index` and declared slots of the bound shaders
- [Limits](limits.md) - size limits on expressions, pools, paths and INI values
- [Literals](literals.md) — binary and enumeration literals
- [Indexed IniParams](ini-params.md) - packed indices, component indices and range fills

## Examples

A minimal expression. `*` binds tighter than `+`, so `x0` is set to `7`:

```ini
[CommandListFoo]
x0 = 1 + 2 * 3
```

A scale from globals and a local, with a comparison in an `if`:

```ini
[Constants]
global $strength = 0.75

[CommandListTint]
local $boost = $strength * 2
if $boost > 1
  x0 = 1
else
  x0 = $boost
endif
```

The `if` branch caps `x0` at `1`. The `else` branch sets `x0` to `$boost`.
