# Copy Render Target

The game draws a scene into a render target, and a later draw needs that picture. The mod copies render target `o0` into a custom resource after the scene draw, then binds the copy to a texture slot for the later draw.

```ini
[ResourceSceneColor]

[ResourceSavedTexture]

[ShaderOverrideScene]
hash = 0123456789abcdef
; Copy render target 0 after this draw.
post ResourceSceneColor = copy o0

[ShaderOverrideBlend]
hash = fedcba9876543210
ResourceSavedTexture = ref ps-t0
ps-t0 = ref ResourceSceneColor
; After the draw, bind the game's texture again.
post ps-t0 = ref ResourceSavedTexture
```

The hashes are placeholders. Replace them with the hashes of the shaders that draw the scene and the later pass.

## How it works

* `[ResourceSceneColor]` declares the destination of the copy. It needs no size or format: the copy creates the texture from the description of `o0`, and creates it again when that description changes.
* `post ResourceSceneColor = copy o0` runs after each draw of the scene shader. `o0` is the first render target, and `copy` writes its contents into the resource.
* `ps-t0 = ref ResourceSceneColor` binds the copy for the later draw. `ref` binds the resource without a second copy.
* `ResourceSavedTexture = ref ps-t0` keeps a reference to the game's texture, and the `post` line binds it again after the draw.

The copy holds the picture as it was after the last scene draw. The later draw can read it while it writes to the render target itself.

## Adapting it

* Use `o1` or another index to copy another render target. Declare one resource for each copied target.
* Bind the copy to any slot the later shader reads, such as `ps-t3`.
* Add `max_copies_per_frame = 1` to `[ResourceSceneColor]` when the shader draws many times and the picture after its first draw is enough. See [Resource options](../resources/resource-options.md#max_copies_per_frame).
* A multisampled render target gives a multisampled copy, which a shader cannot read as a plain `Texture2D`. Use `copy resolve_msaa o0` for such a target.

## Related reference

* [Copy command](../commands/copy.md)
* [Resource declaration](../resources/resource-declaration.md)
