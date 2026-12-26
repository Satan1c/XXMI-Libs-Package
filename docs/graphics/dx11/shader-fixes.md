# Shader Fixes

The ShaderFixes folder holds replacement shaders. When the game creates a shader whose hash matches a file in the folder, the DLL uses the file's code instead of the game's shader.

## Folder

The folder is set by `override_directory` in the `[Rendering]` section. The shipped `d3dx.ini` sets:

```ini
[Rendering]
override_directory = ShaderFixes
```

Set `cache_directory` too. Without it, no file in ShaderFixes is used when the game creates a shader.

Use [hunting mode](../../common/hunting.md) to find the hash of a shader you want to replace.

## File names

A file name is the shader hash, a dash, the shader stage and an extension:

```text
0123456789abcdef-ps.txt
```

The hash is 16 hex digits. The stage is one of `vs`, `hs`, `ds`, `gs`, `ps` or `cs`.

| File | Format | Notes |
|------|--------|-------|
| `<hash>-<stage>_replace.txt` | HLSL source | Compiled with D3DCompile. |
| `<hash>-<stage>.txt` | Assembly | Assembled by the DLL. |
| `<hash>-<stage>_replace.bin` | Compiled HLSL | Written by the DLL when `cache_shaders` is 1. |
| `<hash>-<stage>.bin` | Compiled assembly | Written by the DLL when `cache_shaders` is 1. |

Only the `.txt` files are source files. A file with the `.hlsl` or `.asm` extension is not read. A file with extra text in the name, such as `<hash>-<stage>_old.txt`, is not loaded.

## Load order

When the game creates a shader, the DLL tries these steps in order and uses the first one that produces a shader:

1. The compiled HLSL file `_replace.bin`.
2. The HLSL file `_replace.txt`.
3. The compiled assembly file `.bin`.
4. The assembly file `.txt`.
5. The decompiled and recompiled shader, only when the decompile step is enabled and a fix changed the shader (see below).

If no step produces a shader, the game's shader is used.

So a `_replace.txt` file wins over a `.txt` file with the same hash and stage.

When the DLL loads a replacement for a shader that has both HLSL and assembly files, a `DIRE` overlay notice ends with `"<file>" conflicts with "<file>"`. Delete the file you do not want.

## HLSL replacements

An HLSL file is compiled with the entry point `main`:

```hlsl
Texture2D<float4> Albedo : register(t0);
SamplerState LinearSampler : register(s0);

float4 main(float4 pos : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    return Albedo.Sample(LinearSampler, uv) * float4(1, 0, 0, 1);
}
```

The inputs and outputs must match the signature of the game's shader.
The shader model is read from the game's bytecode, so the replacement uses the same model.
Set `model` in the `[ShaderOverride]` section to choose another one.
The DLL compiles with `D3DCompiler_47.dll`, which Windows finds by its normal DLL search. There is no fallback to an older version.

If compilation fails when the game creates the shader, the compiler errors go to the log file only, and the next step runs.
An assembler error is shown as an overlay warning, and the next step runs. A line the assembler cannot parse is shown as an overlay notice; the shader is still used but not cached.
On `reload_fixes`, compile and assembler errors are shown as overlay notices, and the next step runs. If no step produces a shader, the replacement in use stays (see [overlay](overlay.md)).
It also stays when a file compiles but Direct3D cannot create the shader. The assembly file is not tried then.

## Caching

With `cache_shaders = 1` in `[Rendering]`, a successful compile or assembly is written next to the source file as a `.bin` file.
The `.bin` file gets the last write time of its source file.
On the next load, a `.bin` file is used only when its time matches the source file and no include file has changed. With `recursive_include = -1`, the include files are not checked.
If the source was changed, the `.bin` file is skipped and the source is compiled again.

A `.bin` file without a source file is still loaded, and the log shows `WARNING: Unable to validate timestamp of <file>` at level `info`.

## Reloading

Press the `reload_fixes` key to reload the folder without restarting the game.
The shipped key is `no_modifiers VK_F10`, set in the `[Hunting]` section.
The key is registered only when hunting is enabled, so set `hunting` to a value other than 0 to use it.

On reload, the DLL:

- Tries steps 1 to 4 of the [load order](#load-order), with the same checks on `.bin` files. If you delete a `.txt` file and leave its `.bin` file, the `.bin` file is loaded.
- Compiles or assembles a file again only when it or one of its HLSL include files changed.
- Does not write `.bin` files, so a changed file is compiled again at the next launch.
- Goes back to the game's shader when there is no file for it in the folder. This also removes a `[ShaderRegex]` patch until the next config reload.

The overlay shows whether the reload succeeded.

## Decompiling

The decompile step is off by default. It runs only when one of these keys is set in `[Rendering]`:

- `export_hlsl` (default 0)
- `recompile_all_vs`

It writes the decompiled HLSL as `_replace.txt` when `export_hlsl` is 1 or more, or when `export_fixed` is 1 and a fix changed the shader.
With `export_hlsl` set to 1 or more, the file goes to the cache folder, which is `cache_directory`. Otherwise it goes to ShaderFixes.
An existing `_replace.txt` file is not overwritten.

A file named `<hash>-<stage>_bad.txt` in ShaderFixes stops the decompile step for that shader.
