# Binary Flags

This example stores up to 24 independent on/off flags in one INI variable. A key press toggles the flag selected by `$flag_id`, using [bitwise operators](../expressions/operators.md).

```ini
[Constants]
; One bit per flag, bit 0 is the first flag.
global $flags = 0
; Selects the flag that the key toggles, from 0 to 23.
global $flag_id = 0

[KeyToggleFlag]
Key = F7
Run = CommandListToggleFlag

[CommandListToggleFlag]
; Mask with only the selected bit set.
local $flag = 1 << $flag_id

if ($flags & $flag) == 0
    $flags = $flags | $flag
else
    $flags = $flags & ~$flag
endif
```

## How it works

* `[Constants]` declares two global variables. Every command list reads and writes the same values.
* `[KeyToggleFlag]` runs the command list on the key press.
* `local $flag = 1 << $flag_id` builds the mask. `<<` shifts the value 1 left by the flag ID, so flag 3 gives `8`.
* `($flags & $flag) == 0` tests the bit. `&` keeps only the selected bit, so the result is `0` when the flag is off.
* `$flags | $flag` sets the bit. `$flags & ~$flag` clears it, where `~` inverts every bit of the mask.
* The `if` and `else` are required. Two separate `if` blocks would set the bit and clear it again in the same run.

The 24-bit limit comes from the `float32` storage of INI variables. See [Literals](../expressions/literals.md).

## Adapting it

* Read a flag with `if ($flags & (1 << 3)) != 0` in any command list.
* To toggle a different flag with another key, set `$flag_id` in a command list of its own. Do not set it in the key section: the key's `Run` runs before the key writes its new variable values.

```ini
[KeyToggleFlag3]
Key = F6
Run = CommandListToggleFlag3

[CommandListToggleFlag3]
$flag_id = 3
Run = CommandListToggleFlag
$flag_id = 0
```

The last line returns the selection to flag 0 for the first key.

## Related reference

* [Operators](../expressions/operators.md)
* [Key and preset sections](../sections/key-and-preset.md)
