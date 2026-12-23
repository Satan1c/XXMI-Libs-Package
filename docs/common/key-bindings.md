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

### Gamepad

A gamepad name is `XB_` followed by a button or trigger. `XB_` reads any connected controller, and `XB1_` to `XB4_` read one of them. Letter case does not matter.

| Input | Names |
|-------|-------|
| D-pad | `DPAD_UP`, `DPAD_DOWN`, `DPAD_LEFT`, `DPAD_RIGHT` |
| Buttons | `A`, `B`, `X`, `Y`, `START`, `BACK`, `GUIDE` |
| Shoulders and sticks | `LEFT_SHOULDER`, `RIGHT_SHOULDER`, `LEFT_THUMB`, `RIGHT_THUMB` |
| Triggers | `LEFT_TRIGGER`, `RIGHT_TRIGGER` |

- `GUIDE` works only with `xinput1_3.dll` or `xinput1_4.dll`.
- A trigger goes from 0 to 255 and counts as pressed above 30. Add `> threshold` to change that, as in `XB_LEFT_TRIGGER > 128`.
- Do not start a line with a trigger when it has other keys: the keys after it are ignored. Put another key first, and write a threshold without spaces, as in `XB_A XB_LEFT_TRIGGER>128`.
- `no_` works as it does for keys, as in `no_XB_B`. While the controller is not connected, no gamepad name matches, with or without `no_`.

```ini
[KeyGamepadToggle]
key = XB_LEFT_SHOULDER XB_DPAD_UP
type = toggle
x = 1

[KeySecondPlayer]
; Only controller 2, with the trigger more than half pulled.
key = XB2_RIGHT_TRIGGER > 128
type = hold
y = 1
```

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
