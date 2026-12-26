# Input settings

These keys are in the `[Input]` section. Key binding syntax is described in [key-bindings.md](../key-bindings.md).

## Keys

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `input` | bool | `true` | `1` | When false, input is disabled from the start. | Restart |
| `input_disable_mode` | `mods`, `all` | `mods` | `mods` | Which key bindings are disabled while input is off. `mods` disables only bindings from mod INI files, see [Disabling keys](../key-bindings.md#disabling-keys). `all` disables every binding. | Yes |
| `toggle_input` | key binding | none | `ctrl alt shift VK_END` | Turns input on and off. The toggle itself cannot be disabled. | Yes |

## Examples

### Start with input disabled

```ini
[Input]
input = 0
```

The value of `input` is read only at the first load.
With the default `[System]` delay settings, `input` in an included file is ignored and a warning is logged.
Change it in `d3dx.ini` and restart the game.

### Disable every binding while input is off

```ini
[Input]
input_disable_mode = all
```

## Complete example

```ini
[Input]
input = 1
input_disable_mode = mods
toggle_input = ctrl alt shift VK_END
```
