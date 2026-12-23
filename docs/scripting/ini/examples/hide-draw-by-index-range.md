# Hide Draw by Index Range

A mesh has a part that the mod wants to hide. The draw call for that part is matched by its first index and index count, and the draw is skipped. Other draws of the same mesh are not changed.

```ini
[TextureOverrideHidePart]
; Replace with the hash of the mesh's texture.
hash = 12345678
; Matches only the draw that starts at index 300 and uses 600 indices.
match_first_index = 300
match_index_count = 600
Run = CommandListHidePart

[CommandListHidePart]
handling = skip
```

## How it works

* `match_first_index` and `match_index_count` are checked against the draw call. The override runs only when both match.
* `Run = CommandListHidePart` starts the command list when the override matches.
* `handling = skip` skips the draw call. The skip applies to this draw only.

Both values must match exactly. To match a range, use a comparison such as `match_first_index = >=300`, which the match syntax accepts.

## Adapting it

* Use the first index and index count from your frame analysis. Hide a second part with a second override section.
* Add a `match_vertex_count` line to narrow the match further.

## Related reference

* [Texture override sections](../sections/texture-override.md)
* [Commands](../commands/README.md)
