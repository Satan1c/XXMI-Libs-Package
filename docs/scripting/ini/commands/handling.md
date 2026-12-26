# Handling a Draw Call

`handling` skips the game's draw call or stops the running command lists.

| Line | Effect | Default list |
| --- | --- | --- |
| `handling = skip` | The game's draw or dispatch call does not run. All command lists continue. | Pre list |
| `handling = abort` | The command lists stop. The game's draw or dispatch call still runs. | Pre and post list |

The case of the letters does not matter. Any other value logs `Unrecognised entry: handling = <value>` and the line is ignored.

## Skip

```ini
[TextureOverrideHideShadow]
hash = 0123abcd
handling = skip
```

`handling = skip` stops one call: the draw or dispatch call that the command list runs for. The next call is not affected.

These still run:

- The lines after `handling = skip` in the same list.
- The post list.
- Your own draws, such as `DrawIndexed = auto` or `Draw = from_caller`, also after the skip line.

So `handling = skip` and a custom draw together replace the game's draw. This example draws a mesh with other buffers:

```ini
[ResourceBodyVertices]
type = Buffer
stride = 44
filename = body.vb

[ResourceOldVertices]

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
CheckTextureOverride = ib

[TextureOverrideBodyMesh]
hash = 4444dddd
handling = skip
ResourceOldVertices = ref vb0
vb0 = ref ResourceBodyVertices
Draw = from_caller
vb0 = ref ResourceOldVertices
```

`Draw = from_caller` repeats the skipped call with the new vertex buffer. The last line binds the game's buffer again, because later draws would otherwise use the mod's buffer. [Replace a mesh](../../../guides/replace-a-mesh.md) builds the full version step by step.

The skip must run before the game's call. `post handling = skip` runs after it and has no effect.

## Abort

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
if $mod_enabled == 0
    handling = abort
endif
CheckTextureOverride = ps-t0

[Constants]
global $mod_enabled = 1
```

`handling = abort` stops the list that runs it and every list that called it, up to the section that started the run. A list called with `Run` cannot stop only itself. To leave one list early, put its remaining lines in an `if` block.

These do not run:

- The lines after `handling = abort` in the same list.
- The remaining lines of the lists that called it with `Run`, `CheckTextureOverride` or a custom shader.
- The other `[TextureOverride]` sections that the same `CheckTextureOverride` matched.

These still run:

- The game's draw call, unless a `handling = skip` ran before the abort.
- The command lists of the other shaders of the same draw. An abort in the list of the vertex shader does not stop the list of the pixel shader.
- The command lists of the next draw call.

Commands that ran before the abort keep their effect. A resource that is bound to a slot stays bound.

### Abort and the post list

The post list of the section that started the run is a separate run. Without a prefix, `handling = abort` is in both lists, so it stops each of them at its own position. Post lines above it still run. `pre handling = abort` stops only the pre list, and `post handling = abort` stops only the post list.

`pre Run = CommandListFoo` and `post Run = CommandListFoo` run both lists of `[CommandListFoo]` one after the other in one run. There, an abort in the pre list also stops the post list.

### Share one check between sections

Because the abort also stops the calling lists, one command list can hold a check for many sections:

```ini
[Constants]
global $mod_enabled = 1

[KeyModEnabled]
key = F6
type = toggle
$mod_enabled = 0

[CommandListStopWhenOff]
if $mod_enabled == 0
    handling = abort
endif

[ShaderOverrideBody]
hash = 2222bbbb3333cccc
Run = CommandListStopWhenOff
CheckTextureOverride = ps-t0

[ShaderOverrideFace]
hash = 3333cccc4444dddd
Run = CommandListStopWhenOff
CheckTextureOverride = ps-t0
```

While `$mod_enabled` is `0`, neither section reaches its `CheckTextureOverride` line, and the game draws its own textures.

## Where It Works

| Section | `handling = skip` | `handling = abort` |
| --- | --- | --- |
| `[ShaderOverride]`, `[ShaderRegex]` | Yes | Yes |
| `[TextureOverride]` | Yes, when a `CheckTextureOverride` line runs the section for a call | Yes |
| `[CommandList]`, `[CustomShader]` | Yes, when one of the sections above runs it | Yes |
| `[Present]`, `[Constants]`, `[ClearRenderTargetView]` and the other clear sections | No | Yes |
| `[Key]`, `[Preset]` | No | Yes |

Without a running call, `handling = skip` does nothing and writes `No active draw call to skip` to the [frame analysis](../../../common/frame-analysis.md) log.

### Compute dispatch

A dispatch runs only the `[ShaderOverride]` or `[ShaderRegex]` section of the bound compute shader. `handling = skip` in that section, or in a list that it runs, stops the dispatch:

```ini
[ShaderOverrideParticles]
; Hash of a compute shader.
hash = 5555dddd6666eeee
handling = skip
```

### Clear calls

`handling` has no effect on a clear. The game's `ClearRenderTargetView`, `ClearDepthStencilView` and unordered access view clears always run. `handling = abort` in a clear section stops only the section's own commands. On a clear or a `src-` check, `this` can only be read. An assignment to it does nothing and gives a warning.

## Related

- [Draw and dispatch](draw.md): the draws that can replace a skipped call.
- [Hide draw by index range](../examples/hide-draw-by-index-range.md): skip one part of a mesh.
- [Command lists](../command-lists/README.md): pre and post lists.
