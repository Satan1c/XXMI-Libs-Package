# Constants and Present

Command lists that the parser runs at fixed points in the frame, and the global variables that `[Constants]` declares.

## Constants

`[Constants]` has two parts.

- Lines whose key starts with variable flags that include `global` are variable declarations. `persist` and `locked` are optional extra flags; a line with one of them but without `global` logs `Unrecognised entry`. The declaration syntax is described in [Variables](../variables/README.md).
- All other lines form a command list. It runs when the context is created and again when the config is reloaded. The config is also reloaded once at the first Present after `config_initialization_delay` seconds, so the list runs twice at startup. Lines from included files run only the second time, unless [`skip_early_includes_load`](../../../common/settings/system.md) is off. A negative `config_initialization_delay` turns the second load off, and included files are then read at launch. A list that uses a resource that is still loading runs when the resource is ready. See [Async loading](../../../graphics/dx11/async-loading.md).

A declaration with an illegal name logs an `Illegal Global Variable Name` warning. A second declaration of the same name logs a `Redeclaration of` warning and is ignored, so the first one keeps its value. Declaring a variable without a value sets it to 0. A declaration with a value that is not a constant is dropped.

```ini
[Constants]
global $night_mode = 0
global $fade_speed = 0.5
Run = CommandListSetup

[CommandListSetup]
x = $fade_speed
```

## Present

`[Present]` is a command list. It runs once for each Present call. The main part runs first, before that frame's key input and preset updates and before the overlay is drawn. The post part runs after the game's Present returns.

```ini
[Present]
Run = CommandListPerFrame

[CommandListPerFrame]
y = time
```

## Clear sections

`[ClearRenderTargetView]`, `[ClearDepthStencilView]`, `[ClearUnorderedAccessViewUint]` and `[ClearUnorderedAccessViewFloat]` are command lists. Each runs when the game calls the matching clear: the main part before the clear, the post part after it. `this` is the view that is cleared.

## Pre and post lines

A line that starts with `post ` (with a space) goes into the post part of the list, which runs after the main part. A line that starts with `pre ` goes into the main part. The rules for command lists are in [Command Lists](../command-lists/README.md).

## Built-in sections

The fork defines these sections. Run them with `Run`, for example `Run = BuiltInCustomShaderDisableScissorClipping`.

| Section | Effect |
| --- | --- |
| `BuiltInCustomShaderDisableScissorClipping` | Repeats the game's draw call with the scissor test off, and skips the original call. The other rasterizer state is kept. |
| `BuiltInCustomShaderEnableScissorClipping` | The same with the scissor test on. |
| `BuiltInCommandListUnbindAllRenderTargets` | Unbinds render targets `o0` to `o7` and the depth target `oD`. |

## Example

Minimal:

```ini
[Present]
Run = CommandListPerFrame
```

Realistic: a flag set by one key and read each frame.

```ini
[Constants]
global $hide_hud = 0

[KeyHideHud]
key = H
type = toggle
$hide_hud = 1

[Present]
Run = CommandListHideHud

[CommandListHideHud]
x = $hide_hud
```
