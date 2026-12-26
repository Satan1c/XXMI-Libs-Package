# Command List Callbacks

A shared library INI handles the draw calls of a character. Other mods need to run their own commands at one point of that handling, without editing the library. The library exposes an empty command list as a hook, and other namespaces point the hook at their own command lists. See [Proxy command lists](../command-lists/README.md#proxy-command-lists).

## Library

The library runs an empty `CommandListOnCharacterDraw` at the point where the hook fires:

```ini
; Mods\CharacterLib\lib.ini
namespace = CharacterLib

[Constants]
global $character_drawn = 0

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
Run = CommandListCharacter

[CommandListCharacter]
; The library's own work goes here.
$character_drawn = 1

; Hook point. Empty by default, so this does nothing until another namespace attaches to it.
Run = CommandListOnCharacterDraw

[CommandListOnCharacterDraw]
```

The hashes are placeholders. Replace them with the hashes from your own frame analysis.

## Consumer

Another mod attaches its handler once at startup. It points the library's hook at its own command list:

```ini
; Mods\Outfit\outfit.ini
namespace = Outfit

[Constants]
CommandList\CharacterLib\OnCharacterDraw = ref CommandListOutfitHandler

[ResourceSavedTexture]

[ResourceOutfitTexture]
filename = outfit.dds

[CommandListOutfitHandler]
ResourceSavedTexture = ref ps-t3
ps-t3 = ref ResourceOutfitTexture
; After the draw, bind the game's texture again.
post ps-t3 = ref ResourceSavedTexture
```

`CommandList\CharacterLib\OnCharacterDraw` refers to the library's `[CommandListOnCharacterDraw]` through its namespace. After this assignment, `Run = CommandListOnCharacterDraw` in the library runs `CommandListOutfitHandler`.

A command list of another namespace can be redirected only while it is empty, in any section, `[Constants]` included. A consumer can attach to the empty hook, but it cannot replace the library's real command lists.

## Detaching and Switching

The reference can change at any time, for example from a key. This version of `outfit.ini` attaches and detaches the handler. It replaces the `[Constants]` section above and adds two sections:

```ini
[Constants]
global $outfit = 1
CommandList\CharacterLib\OnCharacterDraw = ref CommandListOutfitHandler

[KeyToggleOutfit]
Key = F6
type = cycle
$outfit = 0, 1
Run = CommandListApplyOutfit

[CommandListApplyOutfit]
if $outfit == 1
    CommandList\CharacterLib\OnCharacterDraw = ref CommandListOutfitHandler
else
    ; Back to the empty hook.
    CommandList\CharacterLib\OnCharacterDraw = null
endif
```

A `cycle` key runs the command list twice: once before `$outfit` changes and once after. The assignments have no prefix, so they run both times, and the second run uses the new value. Do not put `pre` in front of them, or the hook would follow the old value.

## Chaining Consumers

A consumer that keeps an existing handler can point the hook at its own command list and run the previous handler from there:

```ini
; Mods\OutfitEffects\effects.ini
namespace = Effects

[Constants]
CommandList\CharacterLib\OnCharacterDraw = ref CommandListEffectsHandler

[ResourceSavedTexture]

[ResourceEffectTexture]
filename = effect.dds

[CommandListEffectsHandler]
; Keep the outfit handler.
Run = CommandList\Outfit\OutfitHandler

ResourceSavedTexture = ref ps-t4
ps-t4 = ref ResourceEffectTexture
post ps-t4 = ref ResourceSavedTexture
```

The effects handler runs the outfit handler first, then binds its own texture. The hook holds one reference, so the last assignment wins. Here `effects.ini` must assign the hook after `outfit.ini`. Folders load in alphabetical order, so the folder name must sort after `Outfit`.

An assignment that would form a loop is ignored with a warning, for example `CommandListEffectsHandler = ref CommandList\CharacterLib\OnCharacterDraw` while the hook refers to `CommandListEffectsHandler`. See [Circular references](../command-lists/README.md#circular-references). A loop made of `Run` lines is not detected. It stops at the [recursion limit](../command-lists/README.md#recursion-limit).

## Adapting it

* Add more hook points in the library by placing more empty command lists where the library needs them.
* Choose the hook target from a condition instead of a key by assigning the reference in any command list.

## Related reference

* [Command lists](../command-lists/README.md)
* [Run command](../commands/run.md)
* [Key and preset sections](../sections/key-and-preset.md)
