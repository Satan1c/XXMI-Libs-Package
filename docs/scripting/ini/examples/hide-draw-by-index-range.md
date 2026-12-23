# Hide Draw by Index Range

A mesh has a part that the mod wants to hide. The draw call for that part is matched by its first index and index count, and the draw is skipped. Other draws of the same mesh are not changed.

```ini
[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the mesh.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideHidePart]
; Placeholder: the hash of the mesh's index buffer.
hash = 12345678
; Matches only the draw that starts at index 300 and uses 600 indices.
match_first_index = 300
match_index_count = 600
handling = skip
```

The hashes, the first index and the index count are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideHidePart]` when the section matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `match_first_index` and `match_index_count` are checked against the draw call, in addition to the hash. The section runs only when all three match.
* [`handling = skip`](../commands/handling.md) skips the draw call. The skip applies to this draw only.

A plain number must match exactly. To match a range, write `match_first_index = 300:900` or a comparison such as `match_first_index = >= 300`. See [Match option syntax](../filters/match-syntax.md#numbers).

## Adapting it

* Hide a second part with a second `[TextureOverride]` section that has its own first index and index count.
* If several shaders draw the part, for example one for its shadow, add a `[ShaderOverride]` section for each of them.
* To hide the part only when a key is on, put `handling = skip` inside an `if` block that tests a variable.

## Related reference

* [Texture override sections](../sections/texture-override.md)
* [Handling a draw call](../commands/handling.md)
