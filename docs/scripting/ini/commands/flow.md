# Flow Control and Handling

## If, Elif, Else

```ini
if $mode == 1
  x0 = 1
elif $mode == 2
  x0 = 2
else
  x0 = 0
endif
```

- `if`, `elif`, `else` and `endif` are exact words. `if` needs a space after it.
- `else if` nests an `if` inside the `else` clause. One `endif` closes the whole chain, so `else if` needs no `endif` of its own.

## Local Variables

```ini
local $x = 1
```

`local` declares a variable in the current scope. A name can be declared again in separate branches, such as an `if` and its `else`. Declaring a name that an enclosing scope already has produces a warning, and so does an illegal name. A `local` line cannot be a compound assignment. See [variables](../variables/README.md) for global, persistent and locked variables.

```ini
[CommandListFoo]
if $mode == 1
  local $scale = 2
  x0 = $scale
else
  local $scale = 1
  x0 = $scale
endif
```

Each branch declares its own `$scale`. `$mode` is a global variable declared elsewhere, such as `global $mode = 1` in `[Constants]`.

## Handling a Draw Call

```ini
handling = skip
handling = abort
```

- `handling = skip` adds a skip command to the pre list. It skips the game's draw call for the current draw. The other pre commands and the post list still run. Outside a draw call, it logs that there is no draw call to skip.
- `handling = abort` adds an abort command to the pre and post lists by default. It stops the command list that runs it and every list that called it. The draw call still runs.

```ini
[TextureOverrideHideShadow]
hash = 0123456789abcdef
handling = skip
```

## Overlay

```ini
special = draw_3dmigoto_overlay
```

Adds the overlay draw to the pre list. The value must be `draw_3dmigoto_overlay`.
