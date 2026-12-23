# Command List Callbacks

A shared library INI handles the draw calls of a character. Other mods need to run their own commands at one point of that handling, without editing the library. The library exposes an empty command list as a hook, and other namespaces point the hook at their own command lists. See [Proxy command lists](../command-lists/README.md#proxy-command-lists).

## Library

The library runs an empty `CommandListOnCharacterDraw` at the point where the hook fires:

```ini
; Mods\CharacterLib\lib.ini
namespace = CharacterLib

[TextureOverrideCharacter]
hash = 12345678
Run = CommandListCharacter

[CommandListCharacter]
$character_drawn = 1

; Hook point. Empty by default, so this does nothing until another namespace attaches to it.
Run = CommandListOnCharacterDraw

[CommandListOnCharacterDraw]
```

## Consumer

Another mod attaches its handler by pointing the library's hook at its own command list:

```ini
; Mods\Outfit\outfit.ini
[Constants]
CommandList\CharacterLib\OnCharacterDraw = ref CommandListOutfitHandler

[CommandListOutfitHandler]
ps-t3 = ref ResourceOutfitTexture
```

`CommandList\CharacterLib\OnCharacterDraw` refers to the library's `[CommandListOnCharacterDraw]` through its namespace. After this assignment, `Run = CommandListOnCharacterDraw` in the library runs `CommandListOutfitHandler`.

## Chaining Consumers

A consumer that keeps an existing handler can point the hook at its own command list and run the previous handler from there:

```ini
; Mods\Effects\effects.ini
[Constants]
CommandList\CharacterLib\OnCharacterDraw = ref CommandListEffectsHandler

[CommandListEffectsHandler]
Run = CommandList\Outfit\OutfitHandler
ps-t4 = ref ResourceEffectTexture
```

The effects handler runs the outfit handler first, then binds its own texture. See [Circular references](../command-lists/README.md#circular-references) before chaining in both directions.

## Adapting it

* Add more hook points in the library by placing more empty command lists where the library needs them.
* Choose the hook target with a key or a condition by assigning the reference from a command list.

## Related reference

* [Command lists](../command-lists/README.md)
* [Run command](../commands/run.md)
