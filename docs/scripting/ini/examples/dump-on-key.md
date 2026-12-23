# Dump on Key

A key press saves a buffer of the character to the frame analysis folder. The buffer is copied on each draw, and the key saves the most recent copy.

```ini
[ResourceCharacterBuffer]
type = Buffer

[TextureOverrideCharacter]
hash = 12345678
; Copy the constant buffer on each draw, so the key has a current copy to save.
ResourceCharacterBuffer = copy vs-cb1

[KeyDumpBuffer]
key = F10
Run = CommandListDumpBuffer

[CommandListDumpBuffer]
dump = ResourceCharacterBuffer
```

The hash is a placeholder. Replace it with the hash of your character's texture.

## How it works

* `[ResourceCharacterBuffer]` declares the buffer that holds the copy.
* `ResourceCharacterBuffer = copy vs-cb1` copies the constant buffer on each draw of the character.
* `[KeyDumpBuffer]` runs the command list on a key press.
* `dump = ResourceCharacterBuffer` writes the copied buffer to the frame analysis folder.

The `dump` command does nothing while frame analysis is off. Start frame analysis before pressing the key. See [Frame analysis](../../../common/frame-analysis.md).

## Adapting it

* Dump a render target or a shader resource instead by copying it into a resource first.

## Related reference

* [Frame analysis](../../../common/frame-analysis.md)
* [Copy command](../commands/copy.md)
* [Debug commands](../commands/debug.md)
