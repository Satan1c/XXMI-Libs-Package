# Replace a Texture

This guide replaces one texture that a pixel shader reads.
The replacement applies only to draw calls that use that shader and that texture.

## What you will build

When the pixel shader `2222bbbb3333cccc` reads the texture `1111aaaa` in slot `ps-t0`, XXMI binds the file `textures/new_diffuse.dds` in its place.

The hashes in this guide are placeholders. They are not real hashes.
Replace `1111aaaa` and `2222bbbb3333cccc` with the hashes from your game before you use the INI.

## What you need

- The mod from [Getting Started](getting-started.md).
- Hunting mode, which gives the hash of the shader. See [hunting](../common/hunting.md).
- Frame analysis, which gives the hash of the texture. See [frame analysis](../common/frame-analysis.md).
- A DDS file with the new texture. It may have another size than the game's texture.

## Steps

### 1. Find the hashes

Set these two keys in the `[Hunting]` section of `d3dx.ini`:

```ini
[Hunting]
hunting = 1
analyse_options = dump_tex dds
```

The key names below are the ones in the sample `d3dx.ini`.

1. Start the game and go to a scene that shows the object.
2. Press `next_pixelshader` (numpad 2) or `previous_pixelshader` (numpad 1) until the object disappears.
   The selected shader draws the object.
3. Press `mark_pixelshader` (numpad 3). This copies the shader hash to the clipboard.
   The sample also writes the shader to `ShaderFixes`. Delete those files if you do not want to edit the shader.
4. Press `analyse_frame` (F8). XXMI writes the textures of every draw to a `FrameAnalysis-<date>` folder next to the DLL.
5. In that folder, find the files whose names contain your shader hash after `ps=`.
   Open them and pick the texture that you want to replace.
6. Press `done_hunting` (numpad +) to clear the selection. Until then the object stays hidden, even after a reload.

The file name gives the slot and the texture hash. A marker such as `!U!` before the hash means that the game changed the texture after creating it. It is not part of the hash.
This file is the texture `1111aaaa` in slot `ps-t0`, in a draw that uses the pixel shader `2222bbbb3333cccc`:

```text
000123-ps-t0=1111aaaa-vs=5555eeee6666ffff-ps=2222bbbb3333cccc.dds
```

### 2. Declare the replacement texture

Add a `[ResourceNewDiffuse]` section to `Mods/MyFirstMod/mod.ini`:

```ini
[ResourceNewDiffuse]
filename = textures\new_diffuse.dds
```

- `filename` loads the file. The file sets the size and format, so the section needs no `type`.
- A relative path is looked up next to the `.ini` file, so the file goes in `Mods/MyFirstMod/textures/`.
  See [resource declaration](../scripting/ini/resources/resource-declaration.md).

### 3. Check the texture on the shader

Add a `[ShaderOverride]` section that runs a texture check for `ps-t0`:

```ini
[ResourceOldDiffuse]

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
ResourceOldDiffuse = ref ps-t0
CheckTextureOverride = ps-t0
post ps-t0 = ref ResourceOldDiffuse
```

- `hash` selects the pixel shader.
- `CheckTextureOverride = ps-t0` checks the texture bound to slot `ps-t0` and runs the matching `[TextureOverride]` sections.
  The shader section does not replace anything by itself.
- `ResourceOldDiffuse = ref ps-t0` remembers the game's texture. `ref` stores a reference and copies no data.
- `post ps-t0 = ref ResourceOldDiffuse` binds the game's texture again after the draw.
  Without it the new texture stays bound, and later draws that do not set `ps-t0` read it too.

### 4. Replace the texture

Add a `[TextureOverride]` section that matches the texture hash:

```ini
[TextureOverrideDiffuse]
hash = 1111aaaa
this = ref ResourceNewDiffuse
```

- `hash` selects the texture that the check in step 3 finds.
- `this` is the slot that was checked, `ps-t0`. `this = ref ResourceNewDiffuse` binds the file to that slot.
- The commands in this section run only from a `CheckTextureOverride`. Creating or binding the texture does not run them.

The complete `mod.ini` for this guide:

```ini
[Constants]
global $strength = 1.0

[KeyToggleStrength]
Key = z
type = toggle
$strength = 0.0

[ResourceNewDiffuse]
filename = textures\new_diffuse.dds

[ResourceOldDiffuse]

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
ResourceOldDiffuse = ref ps-t0
CheckTextureOverride = ps-t0
post ps-t0 = ref ResourceOldDiffuse

[TextureOverrideDiffuse]
hash = 1111aaaa
this = ref ResourceNewDiffuse
```

### 5. Check the result

Reload the config with `reload_config` (F10 in the sample `d3dx.ini`), or restart the game.
The object should show the new texture.

## Common mistakes

- **Nothing changes.** `CheckTextureOverride` is missing from the shader section, so the texture section never runs.
- **The wrong object changes.** The shader hash or the texture hash is wrong. Both hashes must match the draw.
- **The colours are wrong.** The file has another format than the game's texture, for example sRGB in place of linear.
- **The shader reads nothing.** The shader expects another kind of texture in that slot, such as a cube map or an array.
- **The file is not found.** The path in `filename` is relative to the `.ini` file that declares the section.

## Reference

- [TextureOverride](../scripting/ini/sections/texture-override.md)
- [ShaderOverride](../scripting/ini/sections/shader-override.md)
- [Copy and bind](../scripting/ini/commands/copy.md)
- [Frame analysis](../common/frame-analysis.md)
- [Live reload](../common/live-reload.md)
