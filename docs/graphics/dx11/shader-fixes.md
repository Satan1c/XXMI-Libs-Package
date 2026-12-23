# Shader Fixes

The ShaderFixes folder holds replacement shaders. When the game creates a shader whose hash matches a file in the folder, the DLL uses the file's code instead of the game's shader.

## Folder

The folder is set by `override_directory` in the `[Rendering]` section. The shipped `d3dx.ini` sets:

```ini
[Rendering]
override_directory = ShaderFixes
```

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

Only the `.txt` files are source files. A file with the `.hlsl` or `.asm` extension is not read.

## Load order

When the game creates a shader, the DLL tries these steps in order and uses the first one that produces a shader:

1. A binary file: `_replace.bin`, then `.bin`.
2. The HLSL file `_replace.txt`.
3. The assembly file `.txt`.
4. A decompiled HLSL file, only when the decompile step is enabled (see below).

If no step produces a shader, the game's shader is used.

So a `_replace.txt` file wins over a `.txt` file with the same hash and stage.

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

If compilation fails, the compiler errors go to the log file only, and the next step runs.
Errors from the assembler are shown as an overlay notice (see [overlay](overlay.md)).

## Caching

With `cache_shaders = 1` in `[Rendering]`, a successful compile or assembly is written next to the source file as a `.bin` file.
The `.bin` file gets the last write time of its source file.
On the next load, a `.bin` file is used only when its time matches the source file.
If the source was changed, the `.bin` file is skipped and the source is compiled again.

A `.bin` file without a source file is still loaded, and the DLL logs a warning.

## Reloading

Press the `reload_fixes` key to reload the folder without restarting the game.
The shipped key is `no_modifiers VK_F10`, set in the `[Hunting]` section.
The key is registered only when hunting is enabled, so set `hunting` to a value other than 0 to use it.

On reload, the DLL:

- Reads the `.txt` files only. `.bin` files are not reloaded.
- Compiles or assembles a file again only when its last write time changed.
- Keeps the game's shader for a file that was removed from the folder.

The overlay shows whether the reload succeeded.

## Decompiling

The decompile step is off by default. It runs only when one of these keys is set in `[Rendering]`:

- `export_hlsl` (default 0)
- `fix_sv_position` (default 0)
- `recompile_all_vs`

When it runs, it writes the decompiled HLSL as `_replace.txt`.
With `export_hlsl` set to 1 or more, the file goes to the cache folder, which is `cache_directory`. Otherwise it goes to ShaderFixes.
An existing `_replace.txt` file is not overwritten.

A file named `<hash>-<stage>_bad.txt` in ShaderFixes stops the decompile step for that shader.
