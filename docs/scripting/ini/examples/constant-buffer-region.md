# Constant Buffer Region

The game packs the data of many objects into one large constant buffer and binds a window of it for each draw. A compute shader needs only the bone matrices of the current object, which start `256` bytes into that window and take `3072` bytes. [Resource regions](../resources/resource-regions.md) reference exactly that part of the buffer.

```ini
[TextureOverrideCharacter]
hash = 12345678
Run = CommandListSkinning

[CommandListSkinning]
; Byte offset of the window that the game bound for this draw.
$base = vs-cb1->Offset

; Reference the bone matrices only. No data is copied.
cs-cb0 = ref vs-cb1->Region($base + 256, 3072)

Run = CustomShaderSkinning
cs-cb0 = null
```

## How it works

* `[TextureOverrideCharacter]` runs the command list on each draw of the character.
* `vs-cb1->Offset` gives the offset of the window that the game bound to `vs-cb1`. The offset is stored in a variable, because the region is built from it.
* `vs-cb1->Region($base + 256, 3072)` builds a region of the buffer, starting `256` bytes after the window start and `3072` bytes long. `ref` binds that region to `cs-cb0`, so the shader sees the bone data at its first constant.
* `cs-cb0 = null` removes the binding after the custom shader runs, so later draws do not see the region.

The values `256` and `3072` are multiples of 256 bytes, which matches the alignment Direct3D 11 requires for constant buffer regions.

## Checking the Window Size

Some games bind the whole buffer for small objects and a window for large ones. `vs-cb1->Size` gives the size of the visible region, so the script can choose the offset for each case:

```ini
if vs-cb1->Size == 4096
    cs-cb0 = ref vs-cb1
else
    cs-cb0 = ref vs-cb1->Region(vs-cb1->Offset + 256, 3072)
endif
```

The `4096` in this example is a placeholder for the size your game uses. Read the size from your own frame analysis.

## Adapting it

* Change `256` and `3072` to the offset and size of the data your shader reads.
* To keep the data for later frames, copy the region instead of referencing it. Declare the destination first, for example `[ResourceBones]` with `type = Buffer`, and use `ResourceBones = copy vs-cb1->Region($base + 256, 3072)`.

## Related reference

* [Resource regions](../resources/resource-regions.md)
* [Resource metadata](../resources/resource-metadata.md)
