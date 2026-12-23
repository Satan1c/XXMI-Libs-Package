# Conditional Draw

The mod changes the vertex buffer of a draw only when the draw has one of two index counts. Draws with other index counts keep the game's vertex buffer.

```ini
[ResourceSavedVB]

[ResourceBodyLow]
type = Buffer
stride = 40
filename = body_low.buf

[ResourceBodyHigh]
type = Buffer
stride = 40
filename = body_high.buf

[ShaderOverrideBody]
; Placeholder: the hash of the shader that draws the body.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideBody]
; Placeholder: the hash of the body's index buffer.
hash = 12345678
ResourceSavedVB = ref vb0
Run = CommandListChooseBody
; After the draw, bind the game's vertex buffer again.
post vb0 = ref ResourceSavedVB

[CommandListChooseBody]
if index_count == 300
    vb0 = ref ResourceBodyLow
elif index_count == 600
    vb0 = ref ResourceBodyHigh
endif
```

The hashes, the index counts and the stride are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `[ShaderOverrideBody]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideBody]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `index_count` is the index count of the draw call that is running, so it changes for each draw.
* `if` and `elif` compare the count with each value. The first match wins. When neither matches, `vb0` is not changed.
* `vb0 = ref ...` binds a different vertex buffer for each count. `stride` is the size of one vertex in bytes. It must match the vertex layout of the game's draw.
* `ResourceSavedVB = ref vb0` keeps a reference to the game's vertex buffer, and the `post` line binds it again after the draw.

The game's index buffer stays bound, so each replacement file needs its vertices in the same order as the game's vertex buffer.

## Adapting it

* Add an `elif` for each further index count.
* Add an `else` branch with [`handling = skip`](../commands/handling.md) to hide the draws with any other index count.

## Related reference

* [Operands](../expressions/operands.md)
* [Flow control](../commands/flow.md)
* [Commands](../commands/README.md)
