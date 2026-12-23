# Constant Buffer Region

The game packs the data of many objects into one large constant buffer and binds a window of it for each draw with `VSSetConstantBuffers1`. A compute shader needs only the bone matrices of the current object, which start `256` bytes into that window and take `3072` bytes. [Resource regions](../resources/resource-regions.md) reference exactly that part of the buffer.

```ini
[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
Run = CommandListSkinning

[CommandListSkinning]
; Absolute byte offset of the window that the game bound for this draw.
local $base = vs-cb1->Offset

; Reference the bone matrices only. No data is copied.
cs-cb0 = ref vs-cb1->Region($base + 256, 3072)

Run = CustomShaderSkinning
cs-cb0 = null

[CustomShaderSkinning]
cs = skinning.hlsl
cs-u0 = ref ResourceSkinned
Dispatch = 1, 1, 1
cs-u0 = null

[ResourceSkinned]
type = RWBuffer
format = R32G32B32A32_FLOAT
array = 64
```

The hashes, offsets and sizes are placeholders. Replace them with the values from your own frame analysis. `skinning.hlsl` stands for your own compute shader, and the `Dispatch` line and `[ResourceSkinned]` have to fit it.

## How it works

* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* [`vs-cb1->Offset`](../resources/resource-metadata.md#offset) gives the byte offset of the window that the vertex shader sees. It comes from the `FirstConstant` value that the game passed.
* `->Region($byte_offset, $byte_size)` takes an absolute byte offset into the whole buffer. The offset of the window is therefore added to the offset of the bone data inside it.
* `ref` binds the same Direct3D 11 buffer with a new region. The shader sees the bone data as if it started at register `c0`.
* `Dispatch` is inside `[CustomShaderSkinning]`, because the shader is bound only while its section runs.
* `cs-cb0 = null` removes the binding after the pass, so later dispatches do not see the region.

Direct3D 11 requires constant buffer regions to start and end on 256-byte boundaries (multiples of 16 shader constants). `256` and `3072` satisfy this, and so does every window offset that the game binds.

## Copying a Region

To keep the data past this draw, for example to compare the bone matrices of two frames, copy the region into a custom resource:

```ini
[ResourceBones]
type = Buffer

[CommandListSaveBones]
local $base = vs-cb1->Offset
ResourceBones = copy vs-cb1->Region($base + 256, 3072)
```

Only `3072` bytes are copied, and they start at offset `0` of `ResourceBones`. `ResourceBones->Size` reads `3072` afterwards. `->Offset` is available only on `vb`, `ib` and constant buffer slots. On a custom resource it returns an [error value](../resources/resource-metadata.md#error-values).

## Checking the Window Size

Some games bind the whole buffer for small objects and a window for large ones. [`vs-cb1->Size`](../resources/resource-metadata.md#size) gives the size of the visible region, so the script can tell them apart before it picks offsets:

```ini
[CommandListBindBones]
if vs-cb1->Size == 4096
    ; The game bound the whole buffer.
    cs-cb0 = ref vs-cb1
else
    cs-cb0 = ref vs-cb1->Region(vs-cb1->Offset + 256, 3072)
endif
```

The `4096` is a placeholder for the size your game uses. A plain `ref vs-cb1` binds the buffer from its start and drops the game's window, so use it only when the whole buffer is bound.

## Adapting it

* Change `256` and `3072` to the offset and size of the data your shader reads. Keep both multiples of 256.
* Use another slot, such as `ps-cb2`, in the same way.

## Related reference

* [Resource regions](../resources/resource-regions.md)
* [Resource metadata](../resources/resource-metadata.md)
* [Custom shader sections](../sections/custom-shader.md)
