# ShaderOverride

Runs command lists for every draw or dispatch that uses a shader with a given hash. It can also set the shader model used when a ShaderFixes shader is replaced.

## Keys

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `hash` | Hexadecimal shader hash | None | Shader hash to match. Required; a section without it logs `Section missing Hash=` and is skipped. |
| `allow_duplicate_hash` | `false`, `true`, `overrule` (or 0, 1, 2) | `false` | Allows other sections with the same hash without a warning (see below). |
| `filter_index` | Float | Not set | Filter index stored with the override. |
| `model` | Text | None | Shader model used when a ShaderFixes shader for this hash is compiled. |
| `depth_filter` | Deprecated | None | Logs a notice. See [Deprecated](../deprecated.md). |
| `disable_scissor` | Deprecated | None | Adds a built-in custom shader run. See [Deprecated](../deprecated.md). |

Any other line is a command. The command lines follow the rules in [Command Lists](../command-lists/README.md).

## Duplicate hashes

Sections with the same hash share one override. Their command lines are added to the same list, in file order.

`filter_index`, `depth_filter`, `backup_filter_index` and `model` come from the last section that sets them. A later section without `filter_index` resets it to not set, even if an earlier section set it.

A duplicate hash logs a `Possible Mod Conflict` warning unless the sections allow it:

- Cooperative: every section with that hash must set `allow_duplicate_hash = true`. If one does not, the warning is logged, and the value stays off for the hash.
- Overrule: one section with `allow_duplicate_hash = overrule` suppresses the warning for the whole hash.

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
run = CommandListHairFix

[ShaderOverrideHairExtra]
hash = 1a2b3c4d
allow_duplicate_hash = true
run = CommandListHairExtra

[CommandListHairFix]
x = 1

[CommandListHairExtra]
y = 1
```

Both sections set `allow_duplicate_hash = true`, so no warning is logged. Both `run` lines are added to the override, in file order. The second section does not set `filter_index`, so `filter_index` is reset to not set.
