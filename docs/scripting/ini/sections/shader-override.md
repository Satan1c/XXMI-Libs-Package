# ShaderOverride

Runs command lists for every draw or dispatch that uses a shader with a given hash. It can also set the shader model used when a ShaderFixes shader is replaced.

## Keys

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `hash` | Hexadecimal shader hash, up to 16 digits, `0x` allowed | None | Shader hash to match. Required; a section without it logs `Section missing Hash=` and is skipped. A bad value logs `Hash parse error` and counts as missing. |
| `allow_duplicate_hash` | `false`, `true`, `overrule` (or 0, 1, 2) | `false` | Allows other sections with the same hash without a warning (see below). |
| `filter_index` | Float | Not set | Value that `ps`, `vs` and the other [shader operands](../expressions/shader-operands.md) read while the shader is bound. |
| `model` | Text | None | Shader model used when a ShaderFixes shader for this hash is compiled. |
| `depth_filter` | Deprecated | None | Logs a notice. It still uses the original shader when the depth state does not match. See [Deprecated](../deprecated.md). |
| `disable_scissor` | Deprecated | None | Adds a built-in custom shader run. See [Deprecated](../deprecated.md). |

Any other line is a command. The command lines follow the rules in [Command Lists](../command-lists/README.md). To skip the draw or dispatch call, use [`Handling = skip`](../commands/handling.md).

## Duplicate hashes

Sections with the same hash share one override. Their command lines are added to the same list, in the order of the section names, ignoring case. In an included file, the name contains the namespace.

`filter_index` and `depth_filter` come from the last section in that order. If that section does not set them, they are not set, even if an earlier section set them. `model` comes from the last section that sets it.

A duplicate hash logs a `Possible Mod Conflict` warning unless the sections allow it:

- Cooperative: every section with that hash must set `allow_duplicate_hash = true`. If one does not, the warning is logged, and the value stays off for the hash.
- Overrule: one section with `allow_duplicate_hash = overrule`, in any position, suppresses the warning for the whole hash.

Section names still need to be unique, or the namespace must make them unique.

## Example

Minimal:

```ini
[ShaderOverrideHair]
hash = 1a2b3c4d
```

Realistic: a fix that runs on every draw with this shader, and a second section from another file that shares the hash.

```ini
[ShaderOverrideHair]
hash = 1a2b3c4d
allow_duplicate_hash = true
filter_index = 1
Run = CommandListHairFix

[ShaderOverrideHairExtra]
hash = 1a2b3c4d
allow_duplicate_hash = true
Run = CommandListHairExtra

[CommandListHairFix]
x = 1

[CommandListHairExtra]
y = 1
```

Both sections set `allow_duplicate_hash = true`, so no warning is logged. Both `Run` lines are added to the override, `CommandListHairFix` first, because `ShaderOverrideHair` sorts before `ShaderOverrideHairExtra`. The second section does not set `filter_index`, so `filter_index` is reset to not set.
