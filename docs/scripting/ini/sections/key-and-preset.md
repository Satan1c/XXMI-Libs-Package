# Key and Preset

`[Key...]` sections bind keyboard or gamepad input to overrides. `[Preset...]` sections hold overrides that a command can trigger.

## Key

A Key section holds the input binding, the press type and the override keys.

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `key` | Input name | None | Input that triggers the section. May repeat. See [Key syntax](../../../common/key-bindings.md#key-syntax) for keyboard and [gamepad](../../../common/key-bindings.md#gamepad) names. |
| `back` | Input name | None | Input that steps a `cycle` back one step. May repeat. |
| `type` | `activate`, `hold`, `toggle`, `cycle` | `activate` | What a press and a release do (see below). |
| `delay` | Integer, milliseconds | 0 | The key must stay down this long before the press counts. |
| `release_delay` | Integer, milliseconds | 0 | The key must stay up this long before the release counts. |

A Key section with neither `key` nor `back` logs `Missing Key=` and is skipped.

`delay` and `release_delay` debounce the input. A bounce restarts the timer, so the event fires only after the key has been steady for the full delay.

### Types

| Type | Press | Release |
| --- | --- | --- |
| `activate` | Applies the override values. Nothing restores them on release. | Nothing. |
| `hold` | Activates the override and saves the values it replaces. | Deactivates it and restores the saved values. |
| `toggle` | Deactivates the override when it is active, otherwise activates it. | Nothing. |
| `cycle` | Moves to the next step. `back` moves to the previous step. | Nothing. |

The `Run` list's main part runs on the press that activates the override. A `hold` key deactivates on release, and a `toggle` key deactivates on the press that turns it off. `activate` and `cycle` have no deactivation step, so the post part of their `Run` list runs at the next Present.

Activation checks `condition` on every press. A false condition makes the press do nothing.

### Override keys

Key and Preset sections take these keys.

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `x`, `y0`, ... | Float | Not set | Sets an IniParam while the override is active. The saved value is restored on deactivation. |
| `$name` | Float | Not set | Sets a variable the same way. |
| `transition` | Integer, milliseconds | 0 | Time to move from the current values to the new ones. 0 changes them at once. |
| `transition_type` | `linear`, `cosine` | `linear` | Curve of the transition. |
| `release_transition` | Integer, milliseconds | 0 | Time to move back to the saved values on deactivation. |
| `release_transition_type` | `linear`, `cosine` | `linear` | Curve of the release transition. |
| `condition` | Expression | None | Activation does nothing while the expression is false. |
| `Run` | Command list name | None | Command list run on each activation. Its post part runs on deactivation, or at the next Present for `activate` and `cycle`. `pre` and `post` prefixes are not read in Key sections. |

### Cycle steps

In a `type = cycle` section, each override key takes a comma-separated list. The first press uses the first item, the second press the second item, and so on. With `smart` on, a press first looks for the step that matches the current values. If the first item already matches, the first press goes to the second item. An empty item uses the default for that step. In a cycle, `condition` and `Run` can hold only ASCII characters.

When a list is shorter than the number of presses, the last item repeats.

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `wrap` | `true`, `false` | `true` | After the last step, the next press goes to the first step. With `false`, the cycle stays on the last step. |
| `smart` | `true`, `false` | `true` | When the current values already match a step, the cycle continues from that step. |

### Example

Minimal:

```ini
[KeyGlow]
key = G
type = toggle
x = 1.0
```

Realistic: a toggle that fades in over 500 ms, and a cycle through three steps with a back key.

```ini
[KeyDayNight]
key = N
type = toggle
x = 1.0
transition = 500
transition_type = cosine
Run = CommandListDayNight

[CommandListDayNight]
y = time

[KeyLevelCycle]
type = cycle
key = F1
back = F2
x = 0, 1, 2
transition = 0, 250, 250
wrap = false
```

`KeyDayNight` fades `x` to 1.0 over 500 ms when a press turns it on. The next press restores `x` at once, because `release_transition` is not set. `CommandListDayNight` stores the time of the press that starts the fade in `y`. `KeyLevelCycle` steps through `x` = 0, 1 and 2. `F2` steps back. `wrap = false` stops the cycle at the last step.

## Preset

A Preset section holds override keys and no `key`. A command starts and stops it.

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `unique_triggers_required` | Integer | 0 | Number of different `preset =` lines that must trigger the preset in one frame. 0 needs one trigger. |

The override keys from the table above apply to presets too.

### Triggering

- `preset = Name` in a command list triggers the preset. The trigger lasts for the frame it is sent in.
- `exclude_preset = Name` blocks the preset for the frame.

Presets update once per Present, after the input events of that frame. A trigger sent during a frame takes effect at the next Present.

A preset stays active only while it is triggered. When a frame has no trigger, or has an exclude, the preset deactivates and restores its saved values.

When several presets change the same IniParam, each one saves the value it finds. The original value comes back when the last active preset that saved it deactivates.

### Example

Minimal:

```ini
[PresetDayNight]
x = 1.0
transition = 500
```

Realistic: the preset activates only when two `preset` lines trigger it in the same frame.

```ini
[PresetDayNight]
x = 1.0
transition = 500
unique_triggers_required = 2

[CommandListOnScene]
preset = DayNight

[CommandListOnSky]
preset = DayNight
```

`preset = DayNight` matches `[PresetDayNight]` by prefix. Both command lists must run in the same frame, or the preset stays inactive. Each `preset =` line counts once per frame, however often it runs. Two such lines in one command list count as two.
