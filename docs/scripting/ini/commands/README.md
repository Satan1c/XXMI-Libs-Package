# Commands

## `SnapshotInitialTextures`

[Captures the initial textures](../filters/texture-filtering.md#capturing-the-initial-texture-snapshot) in the `ps-t` slots declared by the currently bound pixel shader.

```ini
Run = SnapshotInitialTextures
```

A snapshot can be captured only once for a given draw call. Further `SnapshotInitialTextures` calls during that draw call are ignored.

This snapshot is used as the reference state for subsequent [textures filtering operations](../filters/texture-filtering.md).

A snapshot is also captured automatically when the first filter-based slot operation executes without an active snapshot.

## `RestoreInitialTextures`

[Restores the textures](../filters/texture-filtering.md#restoring-the-initial-texture-snapshot) captured by `SnapshotInitialTextures`.

```ini
Run = RestoreInitialTextures
```

It also resets per-slot best-match distances, allowing subsequent [textures filtering operations](../filters/texture-filtering.md) to start with a clean state.

It is generally recommended to restore the initial textures after the draw call that uses the replacements.

## `Store`

Reads a 32-bit floating-point value from a GPU resource and stores it in an INI runtime variable or a [pool variable](../pools/variables.md).

```ini
Store = $out, ResourceFoo, $offset
```

> ⚠️ **`Store` is VERY expensive** unless the value comes from a [cached buffer](#cached-reads). A readback stalls the CPU until the GPU has finished all queued work. Used on every draw call, or even every frame, it **will kill the frame rate**. Gate it so it runs rarely, see [GPU Readback](../examples/gpu-readback.md).

The command takes three arguments:

1. **Output variable** — the INI variable or pool variable that receives the value, such as `$out` or `$PoolFoo[$index]`.
2. **Resource target** — the pipeline slot or custom resource to read from.
3. **Offset expression** — a dynamically evaluated expression specifying which 32-bit value to read.

For example:

```ini
Store = $out, ResourceFoo, 4
```

The offset is interpreted as a **32-bit value index**, so `4` reads the fifth 32-bit value from the resource.

### GPU Readback

`Store` performs **GPU → CPU readback**. The requested data is copied from the GPU resource into a CPU-readable staging buffer and then read by the CPU.

Only the required data is read back whenever possible. For regular buffers, only the requested 4-byte value is copied. For structured buffers, the smallest range containing the required complete structures is copied.

Readback staging buffers are reused across `Store` invocations rather than recreated for every call.

Despite these optimizations, GPU → CPU readback remains **very expensive**: the CPU has to wait for the GPU to finish everything it was given before the value can be read, which serializes the two and can cut the frame rate by a large factor when done frequently. `Store` should therefore only be used when the value is actually needed by the CPU-side INI runtime, there is no other way around it, and the call is guarded so it does not execute on every draw or frame.

### Cached Reads

Buffer types listed in `cache_resource_data` in the `[Rendering]` section are kept in RAM when the game writes them through a `Map` that discards or reads and writes. `Store` reads such a value straight from that copy, with no staging buffer and no stall. With no copy held, `Store` reads from the GPU:

```ini
[Rendering]
cache_resource_data = constant_buffer
```

A buffer is cached when any of its bind flags is listed; `all` covers vertex, index, constant, `shader_resource` and `unordered_access` buffers, and textures are never cached. A copy is dropped when the game writes the buffer with `UpdateSubresource` and when the GPU may have written it, such as a draw or dispatch with it bound as a UAV. `Store` then reads from the GPU until a new copy is captured. See [Resource Data Cache](../../../graphics/dx11/resource-data-cache.md) for every case. So a buffer a compute shader writes every frame is read back every time, like a buffer of a type that is not cached.

See [GPU Readback](../examples/gpu-readback.md) for practical usage patterns.
