# Texture State and GPU Reads

## SnapshotInitialTextures

```ini
Run = SnapshotInitialTextures
```

Captures the textures of the `ps-t` slots that the bound pixel shader declares. [Texture filtering](../filters/texture-filtering.md#capturing-the-initial-texture-snapshot) uses this snapshot as the reference state.

## RestoreInitialTextures

```ini
Run = RestoreInitialTextures
```

[Restores the textures](../filters/texture-filtering.md#restoring-the-initial-texture-snapshot) captured by `SnapshotInitialTextures`. Run the restore in the same draw call as the snapshot, after the draw that uses the replacements. In another draw call or frame, the restore clears the snapshot and does nothing.

Both values go to the pre list by default. Any key accepts them, because the value is matched on its own.

To read or restore the game's binding of a single slot, no snapshot is needed: `src-ps-t0` is what the game last bound to `ps-t0`. See [Game Bindings](../resources/game-bindings.md).

## Store

```ini
Store = $out, ResourceFoo, $offset
```

`Store` reads one 32-bit float from a buffer and writes it to a variable. It takes three arguments:

1. The destination: an INI variable, such as `$out`, or a pool variable, such as `$PoolFoo[$index]`.
2. The source: a resource target.
3. The offset: an expression for the index of the 4-byte value to read. `4` reads the fifth float, because the index counts values and not bytes.

The source must be a buffer, because the DLL does not check its type. Structured buffers are read as a flat sequence of 4-byte values. An offset past the end of the buffer stores `0`. An empty source leaves the variable unchanged and logs a message.

If [`cache_resource_data`](../../../common/settings/rendering.md) keeps a copy of the source buffer in RAM, `Store` reads the value from that copy. Otherwise it copies the value from the GPU into a staging buffer and waits for the GPU. That wait can stall the frame, so run `Store` only when the value is needed, and guard it so it does not run on every draw. See [GPU readback](../examples/gpu-readback.md) for patterns.

`Store` goes to the pre list by default.

## Example

This shader section checks `ps-t0` for a replacement and puts the game's texture back after the draw:

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
Run = SnapshotInitialTextures
CheckTextureOverride = ps-t0
post Run = RestoreInitialTextures
```

`SnapshotInitialTextures` runs first and records the textures before `CheckTextureOverride` lets a matching `[TextureOverride]` section replace `ps-t0`. The `post` prefix moves the restore to the post list, which runs after the game's draw call. Both commands run in the same draw call, so the restore finds the snapshot.
