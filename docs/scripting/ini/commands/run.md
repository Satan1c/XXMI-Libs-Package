# Run, Presets and Limits

## Run a Custom Shader

```ini
Run = CustomShaderFoo
```

The value names a `[CustomShaderFoo]` section. The line goes to the pre list by default. Values that start with `builtincustomshader` are routed the same way.

For what the shader run saves and restores, and the limits that apply to it, see [command lists](../command-lists/README.md).

## Run a Command List

```ini
Run = CommandListFoo
```

The value names a `[CommandListFoo]` section. The line goes to both lists by default. Values that start with `builtincommandlist` are routed the same way.

## Copy a Command List Reference

```ini
CommandListFoo = CommandListBar
CommandListFoo = ref CommandListBar
CommandListFoo = null
```

This line makes `CommandListFoo` run the commands of `CommandListBar`. `ref` is the only option. Any other option logs `CommandList copy source contains invalid options`, and the line still applies. `null` clears the reference. A non-empty list that another namespace defined cannot be overwritten. See [proxy command lists](../command-lists/README.md#proxy-command-lists) for chaining and circular references.

## Presets

```ini
preset = Foo
exclude_preset = Foo
```

`preset` applies the named `[Preset...]` section. `exclude_preset` excludes it. The name can be given with or without the `preset` prefix. The lookup tries the current namespace first, then the global names. In each, it tries the name with the `preset` prefix first, then the name as written. Presets go to the pre list by default.

## Reset Per-Frame Limits

```ini
reset_per_frame_limits = ResourceFoo
reset_per_frame_limits = CustomShaderFoo
```

The value names a resource or a custom shader. A name that matches neither rejects the line. Other values are accepted and reset nothing. The command goes to the pre list by default.

## Check Texture Override

```ini
CheckTextureOverride = ps-t0
CheckTextureOverride = PoolFoo[$index]
```

The value is a target that a copy source accepts, such as `ps-t0`, `vb0` or `PoolFoo[$index]`. Ranges are accepted, such as `ps-t[0:3]` or `PoolFoo[$a:$b]`. A whole pool is rejected with a warning; use a pool element or a pool range.

The command checks the resource that the target names, and runs the pre or post commands of each `[TextureOverride]` section that matches it. A line in the pre phase runs the pre commands, and a line in the post phase runs the post commands. Inside those sections, `this` is the slot or element being checked. A range checks each slot or element in turn, and `this` changes with each one. When no section matches, the command does nothing and logs no warning.

A key in a section that has a post list can start with `pre ` or `post ` to choose its phase. Without a prefix, the line runs in both phases, as described in [phases](README.md#phases).

Example: this `[ShaderOverrideBody]` section checks the first four pixel shader textures:

```ini
[ShaderOverrideBody]
hash = 2222bbbb3333cccc
CheckTextureOverride = ps-t[0:3]
```

Because the line has no prefix, it runs before and after the draw. Each `[TextureOverride]` section that matches a slot runs its pre commands before the draw and its post commands after it. Its `this = ...` line binds the replacement to the slot that matched, as in [replacing a texture](../../../guides/replace-a-texture.md).
