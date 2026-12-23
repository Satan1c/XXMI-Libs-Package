# Hold to Preview

While a key is held, a character uses a preview texture. When the key is released, the game's texture is used again.

```ini
[Constants]
global $preview = 0

[KeyPreview]
key = F7
type = hold
$preview = 1

[ResourceSavedTexture]

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
if $preview
    ResourceSavedTexture = ref ps-t3
    ps-t3 = ref ResourceCharacterPreview
    ; After the draw, bind the game's texture again.
    post ps-t3 = ref ResourceSavedTexture
endif

[ResourceCharacterPreview]
filename = preview.dds
```

The hashes and the slot `ps-t3` are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `type = hold` sets `$preview = 1` while the key is down. On release, the key section writes back the value that `$preview` had before the press.
* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* The `if` block binds the preview texture only while `$preview` is not `0`.
* `ResourceSavedTexture = ref ps-t3` keeps a reference to the game's texture, and the `post` line binds it again after the draw.

## Adapting it

* Use `type = toggle` to switch the preview on with one press and off with the next.
* Add `transition = 300` and `release_transition = 300` to move `$preview` between `0` and `1` over 300 ms. The texture itself does not fade: the `if` block shows it at full strength while `$preview` is above `0`. For a real fade, pass `$preview` to a custom shader through an [IniParam](../../../graphics/dx11/ini-params-in-shaders.md) and blend the two textures there.

## Related reference

* [Key and preset sections](../sections/key-and-preset.md)
* [Flow control](../commands/flow.md)
* [Resource declaration](../resources/resource-declaration.md)
