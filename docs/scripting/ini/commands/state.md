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

[Restores the textures](../filters/texture-filtering.md#restoring-the-initial-texture-snapshot) captured by `SnapshotInitialTextures`. A declared slot that was empty at the snapshot is emptied again. Run the restore in the same draw call as the snapshot, after the draw that uses the replacements. In another draw call or frame, the restore clears the snapshot and does nothing.

Both values go to the pre list by default. Any key accepts them, because the value is matched on its own.

To read or restore the game's binding of a single slot, no snapshot is needed: `src-ps-t0` is what the game last bound to `ps-t0`. See [Game Bindings](../resources/game-bindings.md).

## Store

```ini
Store = $out, ResourceFoo, $offset
Store = $PoolFoo[$first:$last], ResourceFoo, $offset
```

`Store` reads one 32-bit float from a buffer and writes it to a variable, or fills a range of pool variables with consecutive floats. It takes three arguments:

1. The destination: an INI variable, such as `$out`, a pool variable, such as `$PoolFoo[$index]`, or a [pool range](../pools/variables.md#variable-ranges), such as `$PoolFoo[0:15]`. `$PoolFoo[*]` and `$PoolFoo[]` are not accepted.
2. The source: a resource target.
3. The offset: an expression for the index of the 4-byte value to read. `4` reads the fifth float, because the index counts values and not bytes. A range starts reading there and takes as many values as it holds, 16 for `$PoolFoo[0:15]`. A negative offset reads the first value.

A source that is not a buffer stores `0` and logs a message. Structured buffers are read as a flat sequence of 4-byte values. An offset past the end of the buffer stores `0`. A range that crosses the end gets the values before the end, and `0` for the rest. An empty source leaves the variables unchanged and logs a message.

If the source has a copy in the [resource data cache](../../../graphics/dx11/resource-data-cache.md), `Store` reads the value from that copy. Otherwise it copies the value from the GPU into a staging buffer and waits for the GPU. On a deferred context, it stores `0` and warns when the source has no cached copy. A range makes one copy and waits once, however many values it holds, so use it instead of one line per value. The wait can stall the frame, so run `Store` only when the value is needed, and guard it so it does not run on every draw. See [GPU readback](../examples/gpu-readback.md) for patterns.

If the value may be a few frames old, use [`store_async`](#store_async), which never waits.

`Store` goes to the pre list by default.

## store_async

```ini
store_async = $out, ResourceFoo, $offset
store_async = $PoolFoo[$first:$last], ResourceFoo, $offset
```

`store_async` reads 32-bit floats from a buffer like `Store`, but it never waits for the GPU. Each run does two things:

1. It writes the newest finished copy to the destination, if one has finished since the last run.
2. It records a new copy for a later run to read.

The source and the offset work as in `Store`. The destination is one of these:

- An INI variable, such as `$out`, or a pool variable, such as `$PoolFoo[$index]`. It takes one value.
- A [pool range](../pools/variables.md#variable-ranges), such as `$PoolFoo[0:15]`. It takes as many consecutive values as the range holds, 16 here, and all of them come from the same copy. `$PoolFoo[*]` and `$PoolFoo[]` are not accepted.

This reads a 4x4 matrix from a buffer that a compute shader writes every frame:

```ini
[PoolMatrix]
pool_size = 16

[ResourceResult]
type = RWBuffer
format = R32_FLOAT
array = 16

[CustomShaderMeasure]
cs = measure.hlsl
cs-u0 = ref ResourceResult
Dispatch = 1, 1, 1
cs-u0 = null

[Present]
Run = CustomShaderMeasure
store_async = $PoolMatrix[0:15], ResourceResult, 0
```

The rules that differ from `Store`:

- A result is delivered only when the same line runs again. A line that runs once never delivers anything, so do not put it in a list that runs once, such as a key press. Keep running the line until the value arrives.
- The values are late, usually by 1 to 3 frames when the line runs once per frame, and by more when the GPU is further behind. Until the first copy arrives, the destination holds the value it had before, such as its initial value.
- The destination keeps its values whenever there is nothing new to write. A source that is empty or not a buffer, and a read that goes past the end of the buffer, change nothing. Each kind of problem logs one warning per line. `Store` writes `0` for a source that is not a buffer, for an offset past the end, and on a deferred context when the source has no cached copy.
- The copy is recorded where the line stands, so it includes the results of a `Dispatch` that runs before the line, as in the example above.
- All values of one line come from the same copy. Two lines can deliver results of different frames, so read values that belong together with one range.
- The offset and the pool indices are evaluated when the copy is recorded, so a late value goes to the element that was meant then.
- The value always comes from the GPU, also when `cache_resource_data` keeps a copy in RAM.
- On a deferred context the command does nothing and logs a warning once per line, because such a context cannot read from the GPU.
- Each line has room for 6 unfinished copies per device. A line that runs several times per frame fills them, and then skips copies until one finishes. Run it once per frame, and use a pool range instead of one line per value.
- A line that two devices run in turn works for both. The destination holds the value that was delivered last, from either device.

To see which frame a result belongs to, let the shader write a frame number as one of the values. This continues the example above with an array of 17 values, where `measure.hlsl` copies `IniParams[0].x` into the last one:

```ini
[Constants]
global $frame = 0
global $age = 0

[PoolMatrix]
pool_size = 17

[Present]
$frame = $frame + 1
x0 = $frame
Run = CustomShaderMeasure
store_async = $PoolMatrix[0:16], ResourceResult, 0
; How many frames old the matrix in elements 0 to 15 is.
$age = $frame - $PoolMatrix[16]
```

Reloading the configuration with `F10` drops the unfinished copies.

`store_async` goes to the pre list by default.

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
