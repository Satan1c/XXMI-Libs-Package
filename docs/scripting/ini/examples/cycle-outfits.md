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

[ResourceSavedTexture]

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
ResourceSavedTexture = ref ps-t3
Run = CommandListApplyOutfit
; After the draw, bind the game's texture again.
post ps-t3 = ref ResourceSavedTexture

[CommandListApplyOutfit]
if $outfit == 0
    ps-t3 = ref ResourceOutfitA
elif $outfit == 1
    ps-t3 = ref ResourceOutfitB
else
    ps-t3 = ref ResourceOutfitC
endif

[ResourceOutfitA]
filename = outfit_a.dds

[ResourceOutfitB]
filename = outfit_b.dds

[ResourceOutfitC]
filename = outfit_c.dds
```

The hashes and the slot `ps-t3` are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `global persist $outfit = 0` declares the variable with the default `0`. The `persist` flag keeps the value between sessions.
* `[KeyCycleOutfit]` with `type = cycle` steps through the values in `$outfit = 0, 1, 2` on each press. The `wrap` setting of the cycle is on by default, so the value returns to `0` after `2`.
* The key only changes the variable. The texture is bound on each draw of the character, so the new value takes effect on the next draw.
* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* The `if` and `elif` chain picks one of three resource references for `ps-t3`.
* `ResourceSavedTexture = ref ps-t3` keeps a reference to the game's texture. The `post` line runs after the draw and binds it again, so later draws do not read the outfit texture.

## Adapting it

* Add values to the cycle list and matching branches to the `if` chain to add more variants.
* Change `key` to pick another key. Add `back` to step backwards with a second key.
* To replace several slots, save and restore them together. See [Slot range capture](slot-range-capture.md).

## Related reference

* [Key and preset sections](../sections/key-and-preset.md)
* [Persistent variables](../../../common/persistent-variables.md)
* [Resource declaration](../resources/resource-declaration.md)
