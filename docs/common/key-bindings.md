# Key bindings

Key bindings run an action when a key is pressed.
They live in `[Key*]` sections, and presets live in `[Preset*]` sections.

## Key sections

A `[Key*]` section names one or more keys and the values to apply.
A section can set `x`, `y`, `z` or `w` (IniParam values) and `$name` variables.

```ini
[Constants]
global $my_named_variable = 0

[KeyBasicExample]
Key = z
x = 0.98
$my_named_variable = 2
```

### Keys

| Key | Meaning |
|-----|---------|
| `Key` | Key that triggers the section. Repeat the key to bind more keys to one section. |
| `Back` | Key that moves a `cycle` back one step. |

### Types

| Type | Behavior |
|------|----------|
| `activate` (default) | Applies the values on press |
| `hold` | Applies the values while the key is held |
| `toggle` | Applies the values on the first press and restores the previous values on the next press |
| `cycle` | Steps through comma-separated values on each press |

For `cycle`, list the values for each parameter with commas, such as `$some_variable = 0, 1`.
`wrap` (default `true`) returns to the first value after the last one.
`smart` (default `true`) resynchronises to a matching preset before stepping.

### Transitions

| Key | Default | Meaning |
|-----|---------|---------|
| `delay` | `0` | Milliseconds the key must stay pressed before the values apply. Applies to every type. |
| `release_delay` | `0` | Milliseconds the key must stay released before the release takes effect. Applies to every type. |
| `transition` | `0` | Milliseconds to ease to the new values on activation |
| `transition_type` | `linear` | `linear` or `cosine` |
| `release_transition` | `0` | Milliseconds to ease back when the override deactivates |
| `release_transition_type` | `linear` | `linear` or `cosine` |

## Key syntax

- Keyboard keys use their name, such as `z`, `RBUTTON` or `VK_F8`. The `VK_` names are virtual-key codes.
- `no_` before a key means the key must not be held. `NO_VK_DECIMAL` is an example.
- `ctrl`, `alt` and `shift` are modifier names. `no_modifiers` means no modifier may be held.
- Put several keys on one line, separated by spaces, to require all of them together.

## Presets

A `[Preset*]` section sets values the same way as a `[Key*]` section.
It reads `transition` and `release_transition`.

```ini
[Constants]
global $some_variable = 0

[PresetExample]
$some_variable = 1
transition = 100
transition_type = linear
```

## Disabling keys

`input_disable_mode` in the `[Input]` section takes `mods` or `all`. The default is `mods`.

Each key has a scope. Keys in sections under an `include_recursive` path get `mods`, and all other keys get `all`.
