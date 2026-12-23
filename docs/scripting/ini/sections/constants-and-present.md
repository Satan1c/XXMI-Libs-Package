# Constants and Present

Command lists that the parser runs at fixed points in the frame, and the global variables that `[Constants]` declares.

## Constants

`[Constants]` has two parts.

- Lines whose key starts with a variable flag are variable declarations. The flags are `global`, `persist` and `locked`. The declaration syntax is described in [Variables](../variables/README.md).
- All other lines form a command list. It runs when the context is created and again when the config is reloaded.

A declaration with an illegal name logs an `Illegal Global Variable Name` warning. A second declaration of the same name logs a `Redeclaration of` warning and is ignored, so the first one keeps its value. Declaring a variable without a value sets it to 0.

```ini
[Constants]
global $night_mode = 0
global $fade_speed = 0.5
Run = CommandListSetup

[CommandListSetup]
x = $fade_speed
```

## Present

`[Present]` is a command list. It runs once for each Present call.

```ini
[Present]
Run = CommandListPerFrame

[CommandListPerFrame]
y = time
```

## Clear sections

`[ClearRenderTargetView]`, `[ClearDepthStencilView]`, `[ClearUnorderedAccessViewUint]` and `[ClearUnorderedAccessViewFloat]` are command lists. Each runs when the game calls the matching clear.

## Pre and post lines

A line that starts with `post ` (with a space) goes into the post part of the list, which runs after the main part. A line that starts with `pre ` goes into the main part. The rules for command lists are in [Command Lists](../command-lists/README.md).

## Built-in sections

The fork defines these sections. Their names are fixed.

- `BuiltInCustomShaderDisableScissorClipping`
- `BuiltInCustomShaderEnableScissorClipping`
- `BuiltInCommandListUnbindAllRenderTargets`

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
