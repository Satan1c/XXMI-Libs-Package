# Game Bindings

`src-<slot>` reads what the game last bound to a slot, even after a mod has bound something else there. `ps-t0` is the texture in the slot now, and `src-ps-t0` is the texture the game put there.

```ini
[ShaderOverrideBody]
hash = 1111222233334444
ps-t0 = ref ResourceMyTexture
post ps-t0 = ref src-ps-t0
```

The replacement is drawn, and the game's texture is back in `ps-t0` after the draw. No resource has to be declared to save it.

## Slots

| Syntax | Slot |
| ------ | ---- |
| `src-<stage>-t0` | Shader resource, `0` to `127` |
| `src-<stage>-cb0` | Constant buffer, `0` to `13` |
| `src-vb0` | Vertex buffer, `0` to `31` |
| `src-ib` | Index buffer |

`<stage>` is one of `vs`, `hs`, `ds`, `gs`, `ps` or `cs`.

The slot number can be an [expression or a range](slot-indexing.md), as for the plain slot. A range works where the plain slot takes one: in `Dump`, in `CheckTextureOverride` and in a copy to a pool range.

```ini
[ResourceOne]

[PoolTextures]
pool_size = 4

[CommandListRead]
local $i = 3
ResourceOne = ref src-ps-t[$i]
PoolTextures[0:3] = ref src-ps-t[0:3]
CheckTextureOverride = src-ps-t[0:3]
```

The prefix gives a warning when the ini loads, and the line is skipped, on `o`, `oD`, `u`, `so`, `this`, custom resources, pools and every other target.

## Where It Can Be Read

A game binding can stand wherever the plain slot is read: as the source of `copy` and `ref`, in `Store`, `Dump` and `CheckTextureOverride`, in expressions, and with the `->` [members](resource-metadata.md).

```ini
[CommandListInspect]
if src-ps-t0->Width == 1024
    ; The game's texture is 1024 pixels wide.
endif

if @src-ps-t0 != @ps-t0
    ; Something other than the game's texture is bound now.
endif

local $bytes = src-vb0->Size
```

Vertex and index buffers keep the stride, format and offset the game bound them with. Constant buffers keep the range given to `XXSetConstantBuffers1`.

It is read-only. `src-ps-t0 = ...` and `Clear = src-ps-t0` give a warning when the ini loads, and the line is skipped. Inside a section run by `CheckTextureOverride = src-ps-t0`, `this` is the game's resource and an assignment to `this` does nothing except give a warning the first time the line runs: assign to the slot by name instead.

## Empty Slots

An empty slot reads as `null`. A slot is empty when:

- the game bound nothing to it, or bound null;
- the game cleared the state of the context, swapped it for another one, or ran a command list without restoring the state;
- the game has not bound the slot since `src-` came into use, for example right after an ini reload;
- the game resized its swap chain and the slot held a view of the back buffer.

A state swapped in with `SwapDeviceContextState` can already have resources bound. Their `src-` slots still read as empty until the game binds them again.

Each deferred context has its own record. `FinishCommandList(FALSE)` empties it, and `FinishCommandList(TRUE)` keeps it for the next command list.

> **Warning:** After the ini reload that first adds `src-`, every slot is empty until the game binds it. An engine that skips repeated binds can leave a slot empty for some time. Restoring from an empty slot, as `post ps-t0 = ref src-ps-t0` does, unbinds the texture. Restart the game after adding the first `src-` to avoid this.

D3D11 unbinds a texture from its slot when the game binds the same texture as an output. `src-ps-t0` still returns that texture, because the game did not bind anything else to the slot.

## Matching

Every form of [`->Match`](../filters/slot-match.md) takes a game binding.

To check it:

```ini
[FilterFace]
match_width = 1024

[CommandListCheckFace]
if src-ps-t0->Match(FilterFace | cafe86c8)
    ; The game's texture matches, whatever ps-t0 holds now.
endif
```

To take it, there are three forms:

| Line | Effect |
| ---- | ------ |
| `ResourceA = ref src-ps-t0->Match(FilterFace)` | Takes the texture of that slot if it matches. Otherwise nothing is assigned. |
| `ResourceA = ref src-ps-t[FilterFace]` | Takes the best match among all slots of that kind. Reads as `null` when none matches. |
| `ps-t0 = PoolFaces->Match(src-ps-t0)` | Takes the resource stored in a [filter pool](../pools/filter-pools.md) for the game's texture. `$PoolFaces->Match(src-ps-t0)` reads the variable. |

`src-ps-t[FilterFace]` picks the slot with the smallest dHash distance, and the lowest slot number on a tie. It looks at every slot the game has bound, including slots that the current shader does not read. `src-vs-cb[FilterFace]` and `src-vb[FilterFace]` work the same way. The slot is picked again by each line that reads it, so store the texture in a resource when several lines need it.

`src-ps-t0->Match(...)` cannot be assigned to a range or to a slot filter such as `ps-t[FilterFace]`.

## Other Ways to Reach the Game's Texture

| Read | Returns |
| ---- | ------- |
| `ps-t0` | What is bound now, by the game or by a mod. |
| `src-ps-t0` | What the game bound last. It changes when the game binds the slot again. |
| `ResourceSaved = ref ps-t0` | What was bound when that line ran, by the game or by another mod. It stays until the line runs again. |
| [`SnapshotInitialTextures`](../commands/state.md#snapshotinitialtextures) | What was bound to the `ps-t` slots of the current shader when it ran, for one draw call. |

## Cost

Nothing is recorded unless a loaded ini uses `src-`. Once one does, every bind the game makes to these slots is recorded and holds a reference to its resource. An ini reload checks again, and stops recording when no ini uses `src-` any more.

Reading a game binding costs about as much as reading the slot itself. `src-ps-t[FilterFace]` evaluates the filter for every bound slot, so give it description options such as `match_width` to avoid calculating dHashes.

## Examples

### Use the game's texture after replacing it

The replacement shader reads its own texture in `t0` and the original in `t70`, even when another mod has replaced `ps-t0` first:

```ini
[ResourceMyTexture]
filename = MyTexture.dds

[ShaderOverrideBody]
hash = 1111222233334444
ps-t0 = ref ResourceMyTexture
ps-t70 = ref src-ps-t0
post ps-t0 = ref src-ps-t0
post ps-t70 = null
```

### Pick a texture by filter

The game binds the face texture to different slots. This section finds it and binds it to `t70`, or leaves `t70` empty when no slot matches:

```ini
[FilterFace]
match_width = 1024
match_dhash = 56577a2d6a2759a8

[ShaderOverrideBody]
hash = 1111222233334444
ps-t70 = ref src-ps-t[FilterFace]
post ps-t70 = null
```
