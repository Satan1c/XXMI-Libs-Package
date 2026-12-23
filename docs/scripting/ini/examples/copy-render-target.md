# Copy Render Target

The game draws a scene into a render target, and a later pass of the mod needs that picture. The mod copies render target `o0` into a custom resource after the scene draw, then binds the copy to a texture slot in a later draw.

```ini
[ResourceSceneColor]
type = Texture2D

[TextureOverrideScene]
hash = 12345678
; Copy render target 0 after this draw.
post ResourceSceneColor = copy o0

[TextureOverrideBlend]
hash = 87654321
; Bind the copy to ps-t0 for this draw.
ps-t0 = ref ResourceSceneColor
```

The hashes are placeholders. Replace them with the hashes of the scene draw and the later pass.

## How it works

* `[ResourceSceneColor]` declares a 2D texture as the destination of the copy.
* `post ResourceSceneColor = copy o0` runs after the scene draw. `o0` is the first render target, and `copy` writes its contents into the resource.
* `ps-t0 = ref ResourceSceneColor` binds the copy in the later draw. `ref` binds the resource without a second copy.

The copy holds the picture from the scene draw, so the later draw can read it while it draws its own result.

## Adapting it

* Use `o1` or another index to copy another render target. Declare one resource for each copied target.
* Bind the copy to any slot the later shader reads, such as `ps-t3`.

## Related reference

* [Copy command](../commands/copy.md)
* [Resource declaration](../resources/resource-declaration.md)
* [Slot indexing](../resources/slot-indexing.md)
