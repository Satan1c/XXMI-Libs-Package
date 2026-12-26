# Edit a Shader

This guide marks a pixel shader in the game, edits the marked file, and reloads it without restarting the game.

## What you will build

A changed version of one pixel shader, loaded from `ShaderFixes`.
The change in this guide multiplies the output by a fixed colour.

The shader hash in this guide is a placeholder. Use the hash from your game.

## What you need

- The mod from [Getting Started](getting-started.md).
- Hunting mode. See [hunting](../common/hunting.md).

## Steps

### 1. Turn on hunting

Set this key in the `[Hunting]` section of `d3dx.ini`:

```ini
[Hunting]
hunting = 1
```

With `hunting = 0` the marking keys and the `reload_fixes` key are not registered.

### 2. Mark the shader

Start the game and press the keys from the sample `d3dx.ini`:

- `next_pixelshader` (NUMPAD 2) and `previous_pixelshader` (NUMPAD 1) select a pixel shader.
  The object that the selected shader draws disappears.
- `mark_pixelshader` (NUMPAD 3) marks the selected shader.
- `done_hunting` (NUMPAD +) clears the selection. Until then the object stays hidden, even after a reload.

Marking writes one file to `ShaderFixes`, named after the shader hash:

- `<hash>-ps_replace.txt` holds HLSL code. The assembly follows it in a comment.
- `<hash>-ps.txt` holds assembly. The sample settings write it only when the HLSL does not compile, or when a `[ShaderRegex]` group patches the shader.

If either file or its `.bin` file already exists, marking writes nothing.
This guide needs the HLSL file. If you got the assembly file, choose another shader.

### 3. Edit the HLSL file

Open `ShaderFixes/2222bbbb3333cccc-ps_replace.txt` in a text editor.
`main()` returns no value. It writes its result to the output parameter `o0`, which is usually the colour.
Add one line before the last `return;` in `main()`:

```hlsl
o0.xyz *= float3(1.0, 0.8, 0.8);
return;
```

Keep the function signature. The inputs and the output must match what the game's shader passes in and expects.

### 4. Reload the file

Press `reload_fixes` (F10 in the sample `d3dx.ini`).
The overlay shows `successfully reloaded shaders from ShaderFixes`, or `FAILED to reload shaders from ShaderFixes` with the compile error. With `log_level` at `warning` or higher these messages also go to the log.

## Common mistakes

- **The change does not appear.** The file name must be `<hash>-ps_replace.txt`. XXMI reads `<hash>-ps.txt` as assembly, not as HLSL.
- **The reload fails.** The file does not compile. XXMI uses the assembly file of the shader if there is one. Otherwise it keeps the last version that worked, or the game's shader after a restart. The log shows the compile error.
- **Marking does not write the file.** A file for the same shader already exists. Delete it or rename it first. If the overlay says that `override_directory` is not set, set it in `[Rendering]`.
- **The reload key does nothing.** `hunting` is `0`.

## Reference

- [Shader fixes](../graphics/dx11/shader-fixes.md)
- [Hunting](../common/hunting.md)
- [Live reload](../common/live-reload.md)
