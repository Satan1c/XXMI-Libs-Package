# Run, Presets and Limits

## Run a Custom Shader

```ini
Run = CustomShaderFoo
```

The value names a `[CustomShaderFoo]` section. The line goes to the pre list by default. Values that start with `builtincustomshader` are routed the same way.

The run saves and restores the shaders and the blend, depth stencil, rasterizer, topology and pixel shader sampler states that the section sets, and the `cs-t`, `cs-u` and `cs-cb` slots that it writes. It always saves and restores the viewports, the render targets, the depth target and the unordered access views bound with them. It does not restore other bindings, such as `ps-t` textures, `vs-cb` constant buffers, vertex buffers and index buffers, so reset them in the section, for example with `post ps-t100 = null`. See [Running the section](../sections/custom-shader.md#running-the-section).

The pre list of the section runs first and its post list right after it, in whichever phase the `Run` line is. For the limit of runs per frame, see [execution limit](../command-lists/README.md#execution-limit).

## Run a Command List

```ini
Run = CommandListFoo
```

The value names a `[CommandListFoo]` section. The line goes to both lists by default. Values that start with `builtincommandlist` are routed the same way. With a `pre` or `post` prefix, the line runs both lists of the section in that phase.

## Copy a Command List Reference

```ini
CommandListFoo = CommandListBar
CommandListFoo = ref CommandListBar
CommandListFoo = null
```

This line makes `CommandListFoo` run the commands of `CommandListBar`. `ref` is the only option. Any other option logs `CommandList copy source contains invalid options`, and the line still applies. `null` clears the reference. A name that is neither a command list nor `null` rejects the line with `Unrecognised entry`. A non-empty list that another namespace defined cannot be overwritten, in any section, `[Constants]` included. The line is rejected with `Overriding non-empty CommandList from different namespace is not allowed`. See [proxy command lists](../command-lists/README.md#proxy-command-lists) for chaining and circular references.

## Presets

```ini
Preset = Foo
exclude_preset = Foo
```

`Preset` applies the named `[Preset...]` section. `exclude_preset` excludes it. The name can be given with or without the `preset` prefix. The lookup tries the current namespace first, then the global names. In each, it tries the name with the `preset` prefix first, then the name as written. A name that matches no preset rejects the line. Presets go to the pre list by default.

## Reset Per-Frame Limits

```ini
reset_per_frame_limits = ResourceFoo
reset_per_frame_limits = CustomShaderFoo
```

The value names a resource or a custom shader. Any other value, or a name that does not exist, rejects the line with `Unrecognised entry`. The command goes to the pre list by default.

## Check Texture Override

```ini
CheckTextureOverride = ps-t0
CheckTextureOverride = PoolFoo[$index]
```

The value is a target that a copy source accepts, such as `ps-t0`, `vb0` or `PoolFoo[$index]`. Ranges are accepted, such as `ps-t[0:3]` or `PoolFoo[$a:$b]`. A whole pool is rejected with a warning; use a pool element or a pool range.

The command checks the resource that the target names, and runs the pre or post commands of each `[TextureOverride]` section that matches it. Without a prefix, the line runs the pre commands in the pre phase and the post commands in the post phase. Inside those sections, `this` is the slot or element being checked. A range checks each slot or element in turn, and `this` changes with each one. When no section matches, the command does nothing and logs no warning.

A key in a section that has a post list can start with `pre ` or `post ` to choose its phase. Without a prefix, the line runs in both phases, as described in [phases](README.md#phases). With a prefix, the line runs the pre commands and then the post commands of the matching sections, all in the phase that the prefix names.

Example: this `[ShaderOverrideBody]` section checks the first four pixel shader textures:

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
CheckTextureOverride = ps-t[0:3]
```

Because the line has no prefix, it runs before and after the draw. Each `[TextureOverride]` section that matches a slot runs its pre commands before the draw and its post commands after it. Its `this = ...` line binds the replacement to the slot that matched, as in [replacing a texture](../../../guides/replace-a-texture.md).
