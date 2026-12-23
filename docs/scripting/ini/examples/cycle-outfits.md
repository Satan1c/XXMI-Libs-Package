# Cycle Outfits

One key cycles through three texture variants of a character. The selected variant is saved in a persistent global variable, so it is still selected after the game restarts.

```ini
[Constants]
; persist keeps the value between sessions.
global persist $outfit = 0

[KeyCycleOutfit]
key = F6
type = cycle
$outfit = 0, 1, 2
Run = CommandListApplyOutfit

[CommandListApplyOutfit]
if $outfit == 0
    ps-t3 = ref ResourceOutfitA
elif $outfit == 1
    ps-t3 = ref ResourceOutfitB
else
    ps-t3 = ref ResourceOutfitC
endif

[TextureOverrideCharacter]
hash = 12345678
Run = CommandListApplyOutfit

[ResourceOutfitA]
filename = outfit_a.dds

[ResourceOutfitB]
filename = outfit_b.dds

[ResourceOutfitC]
filename = outfit_c.dds
```

The hash is a placeholder. Replace it with the hash of your character's texture.

## How it works

* `global persist $outfit = 0` declares the variable with the default `0`. The `persist` flag keeps the value between sessions.
* `[KeyCycleOutfit]` with `type = cycle` steps through the values in `$outfit = 0, 1, 2` on each press. The `wrap` setting of the cycle is on by default, so the value returns to `0` after `2`.
* `Run = CommandListApplyOutfit` runs the command list on each key press. The same command list runs in the texture override, so the selected texture is bound on every draw of the character.
* The `if` and `elif` chain picks one of three resource references for `ps-t3`.

## Adapting it

* Add values to the cycle list and matching branches to the `if` chain to add more variants.
* Change `key` to pick another key. Add `back` to step backwards with a second key.

## Related reference

* [Key and preset sections](../sections/key-and-preset.md)
* [Persistent variables](../../../common/persistent-variables.md)
* [Resource declaration](../resources/resource-declaration.md)
