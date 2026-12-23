# Draw and Dispatch

Draw and dispatch commands issue the matching Direct3D call when the command list runs. Each argument is an expression.

```ini
Draw = 3, 0
DrawIndexed = 36, 0, 0
DrawInstanced = 3, 2, 0, 0
DrawIndexedInstanced = 36, 2, 0, 0, 0
Dispatch = 8, 8, 1
```

## Direct Draw Commands

| Command | Arguments | Direct3D call |
| --- | --- | --- |
| `Draw` | 2 | `Draw(VertexCount, StartVertexLocation)` |
| `DrawAuto` | none | `DrawAuto()`, any text after the key is ignored |
| `DrawIndexed` | 3 | `DrawIndexed(IndexCount, StartIndexLocation, BaseVertexLocation)` |
| `DrawIndexedInstanced` | 5 | `DrawIndexedInstanced(IndexCountPerInstance, InstanceCount, StartIndexLocation, BaseVertexLocation, StartInstanceLocation)` |
| `DrawInstanced` | 4 | `DrawInstanced(VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation)` |
| `Dispatch` | 3 | `Dispatch(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ)` |

A line with the wrong number of arguments is rejected.

## Indirect Draw Commands

| Command | Arguments | Direct3D call |
| --- | --- | --- |
| `DrawInstancedIndirect` | buffer, offset | `DrawInstancedIndirect(buffer, offset)` |
| `DrawIndexedInstancedIndirect` | buffer, offset | `DrawIndexedInstancedIndirect(buffer, offset)` |
| `DispatchIndirect` | buffer, offset | `DispatchIndirect(buffer, offset)` |

The buffer is the first comma-separated item and must be a resource target, such as `ResourceFoo`. A pool match such as `PoolFoo->Match(...)` is rejected.

```ini
DrawInstancedIndirect = ResourceArgs, 16
```

The line is rejected with a warning if a line parsed before it binds the same custom resource to a constant buffer slot by reference, such as `vs-cb0 = ResourceArgs`. The `bind_flags` key of the `[Resource]` section does not count.

## Keyword Values

These values are accepted only as the whole value of the key. The game's own draw call still runs after the pre list unless [`handling = skip`](handling.md) is set, so use that line with `handling = skip` to replace it:

| Line | Behaviour |
| --- | --- |
| `Draw = from_caller` | Issues the same call type with the arguments of the draw call that is running, for any draw or dispatch type. |
| `Draw = auto` | `Draw(count, 0)`, where `count` is the vertex count of the bound vertex buffer. |
| `DrawIndexed = auto` | `DrawIndexed(count, 0, 0)`, where `count` is the index count of the bound index buffer. |
| `DrawIndexedInstanced = auto` | `DrawIndexedInstanced(count, InstanceCount, 0, 0, FirstInstance)`, where `count` is the index count of the bound index buffer and the instance values come from the running draw call. |

When the count cannot be read, or `from_caller` runs with no draw call running, the command issues nothing.

`DrawInstanced = auto` is not accepted.

Draw and dispatch commands go to the pre list by default. See [phases](README.md#phases).
