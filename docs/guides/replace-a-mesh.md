# Replace a Mesh

This guide replaces the vertices and indices of one mesh with buffers loaded from files.
It uses the same check as the [texture guide](replace-a-texture.md), with the index buffer as the checked slot.

## What you will build

When the pixel shader `2222bbbb3333cccc` draws with the index buffer `4444dddd`, XXMI skips the game's draw and draws your mesh in its place.

The hashes in this guide are placeholders. They are not real hashes.
Replace them with the hashes from your game.

## What you need

- The mod from [Getting Started](getting-started.md).
- Hunting mode, which gives the hashes of the shader and the index buffer. See [hunting](../common/hunting.md).
- A binary file with vertex data in the layout that the game uses in `vb0`.
- A binary file with 16-bit or 32-bit indices, as a triangle list if the game draws one.

## Steps

### 1. Find the hashes

Turn on hunting and find the shader hash as in the [texture guide](replace-a-texture.md#1-find-the-hashes).
Press `done_hunting` (numpad +), so that the object is drawn again.
Then press `next_indexbuffer` (numpad 8) or `previous_indexbuffer` (numpad 7) until the object disappears.
Press `mark_indexbuffer` (numpad 9) to copy the index buffer hash, and then `done_hunting` again.

### 2. Find the vertex layout

Set `analyse_options = dump_vb dump_ib txt` in `[Hunting]`, press `reload_config` (F10), and then press `analyse_frame` (F8).
In the `FrameAnalysis-<date>` folder, open the `vb0` and `ib` text files of the draw.
They give the `stride` of the vertex buffer and the `format` of the index buffer.
Your files can hold another number of vertices and indices, but the vertex layout must be the same.

If the draw also has files for `vb1` or higher slots, the game splits the vertex data over several buffers.
Each of them needs a replacement with the same vertex order. This guide replaces only `vb0`.

### 3. Declare the replacement buffers

```ini
[ResourceBodyVertices]
type = Buffer
stride = 44
filename = meshes\body.vb

[ResourceBodyIndices]
type = Buffer
format = DXGI_FORMAT_R16_UINT
filename = meshes\body.ib
```

- `type = Buffer` loads the bytes of the file as they are.
- `stride = 44` sets the bytes per vertex. Use the stride from step 2.
- `format` sets the index size: `DXGI_FORMAT_R16_UINT` for 16-bit indices, `DXGI_FORMAT_R32_UINT` for 32-bit indices.
- `filename` loads the data from `Mods/MyFirstMod/meshes/`.

The sections need no `bind_flags`. XXMI sets them from the `vb0 =` and `ib =` lines in step 5.

### 4. Check the index buffer on the shader

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
CheckTextureOverride = ib
```

### 5. Draw the new mesh

Add a `[TextureOverride]` section that matches the index buffer hash:

```ini
[ResourceOldVertices]

[ResourceOldIndices]

[TextureOverrideBodyMesh]
hash = 4444dddd
handling = skip
ResourceOldVertices = ref vb0
ResourceOldIndices = ref ib
vb0 = ref ResourceBodyVertices
ib = ref ResourceBodyIndices
DrawIndexed = auto
vb0 = ref ResourceOldVertices
ib = ref ResourceOldIndices
```

- `handling = skip` stops the game's own draw. See [Handling a draw call](../scripting/ini/commands/handling.md).
- The two `ResourceOld` lines remember the game's buffers. `ref` stores a reference and copies no data.
- `vb0 = ref ...` and `ib = ref ...` bind the new buffers.
- `DrawIndexed = auto` draws all indices of the bound index buffer.
- The last two lines bind the game's buffers again, so later draws do not use yours.

The complete `mod.ini` for this guide:

```ini
[ResourceBodyVertices]
type = Buffer
stride = 44
filename = meshes\body.vb

[ResourceBodyIndices]
type = Buffer
format = DXGI_FORMAT_R16_UINT
filename = meshes\body.ib

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
CheckTextureOverride = ib

[ResourceOldVertices]

[ResourceOldIndices]

[TextureOverrideBodyMesh]
hash = 4444dddd
handling = skip
ResourceOldVertices = ref vb0
ResourceOldIndices = ref ib
vb0 = ref ResourceBodyVertices
ib = ref ResourceBodyIndices
DrawIndexed = auto
vb0 = ref ResourceOldVertices
ib = ref ResourceOldIndices
```

### 6. Check the result

Reload the config with `reload_config` (F10 in the sample `d3dx.ini`), or restart the game.
The object should use the new mesh.

## Common mistakes

- **Nothing changes.** `CheckTextureOverride = ib` is missing, or one of the hashes does not match the draw.
- **The object disappears.** The game's draw is skipped, but yours draws nothing. Check the `filename` and `format` of the index buffer.
- **The mesh is stretched or torn.** The `stride` or the vertex layout differs from the game's, the index `format` is wrong, or the game also uses `vb1` or higher slots.
- **The mesh is drawn several times.** The game draws parts of the mesh from one index buffer.
  Add `match_first_index` to the `[TextureOverride]` section to match one part, and skip the other parts with sections of their own.
- **The shadow or the outline keeps the old shape.** The game draws them with other shaders. Add a `[ShaderOverride]` section with `CheckTextureOverride = ib` for each of them.
- **Only one copy of the object is left.** The game draws several instances in one call. Use `DrawIndexedInstanced = auto`.
- **The file is not found.** A relative `filename` starts at the folder of the `.ini` file that declares the section.

## Reference

- [Resource declaration](../scripting/ini/resources/resource-declaration.md)
- [TextureOverride](../scripting/ini/sections/texture-override.md)
- [Draw commands](../scripting/ini/commands/draw.md)
- [Handling a draw call](../scripting/ini/commands/handling.md)
- [Copy and bind](../scripting/ini/commands/copy.md)
- [Buffer resizing](../scripting/ini/resources/buffer-resizing.md)
