# Draw and Dispatch

Draw and dispatch commands issue the matching Direct3D call when the command list runs. Each argument is an expression.

```ini
draw = 3, 0
drawindexed = 36, 0, 0
drawinstanced = 3, 2, 0, 0
drawindexedinstanced = 36, 2, 0, 0, 0
dispatch = 8, 8, 1
```

## Direct Draw Commands

| Command | Arguments | Direct3D call |
| --- | --- | --- |
| `draw` | 2 | `Draw(VertexCount, StartVertexLocation)` |
| `drawauto` | none | `DrawAuto()`, any text after the key is ignored |
| `drawindexed` | 3 | `DrawIndexed(IndexCount, StartIndexLocation, BaseVertexLocation)` |
| `drawindexedinstanced` | 5 | `DrawIndexedInstanced(IndexCountPerInstance, InstanceCount, StartIndexLocation, BaseVertexLocation, StartInstanceLocation)` |
| `drawinstanced` | 4 | `DrawInstanced(VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation)` |
| `dispatch` | 3 | `Dispatch(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ)` |

A line with the wrong number of arguments is rejected.

## Indirect Draw Commands

| Command | Arguments | Direct3D call |
| --- | --- | --- |
| `drawinstancedindirect` | buffer, offset | `DrawInstancedIndirect(buffer, offset)` |
| `drawindexedinstancedindirect` | buffer, offset | `DrawIndexedInstancedIndirect(buffer, offset)` |
| `dispatchindirect` | buffer, offset | `DispatchIndirect(buffer, offset)` |

The buffer is the first comma-separated item and must be a resource target, such as `ResourceFoo`. A pool match such as `PoolFoo->match(...)` is rejected.

```ini
drawinstancedindirect = ResourceArgs, 16
```

A custom resource that only has the constant buffer bind flag is rejected as an indirect buffer.

## Keyword Values

These values are accepted only as the whole value of the key. The game's own draw call still runs after the pre list unless `handling = skip` is set, so use that line with `handling = skip` to replace it:

| Line | Behaviour |
| --- | --- |
| `draw = from_caller` | Issues the same call type with the arguments of the draw call that is running, for any draw or dispatch type. |
| `draw = auto` | `Draw(count, 0)`, where `count` is the vertex count of the bound vertex buffer. |
| `drawindexed = auto` | `DrawIndexed(count, 0, 0)`, where `count` is the index count of the bound index buffer. |
| `drawindexedinstanced = auto` | `DrawIndexedInstanced(count, InstanceCount, 0, 0, FirstInstance)`, where `count` is the index count of the bound index buffer and the instance values come from the running draw call. |

When the count cannot be read, or `from_caller` runs with no draw call running, the command issues nothing.

`drawinstanced = auto` is not accepted.

Draw and dispatch commands go to the pre list by default. See [phases](README.md#phases).
