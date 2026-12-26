# Rendering settings

These keys are in the `[Rendering]` section.
The Sample column shows the value in the sample `d3dx.ini`, and `not in sample` marks keys the file does not set.

## Shader and texture hashing

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `shader_hash` | `3dmigoto`, `embedded`, `bytecode` | `3dmigoto` | `3dmigoto` | Hash method used to name shaders. | New shaders only |
| `texture_hash` | integer | `0` | `0` | Non-zero selects the accurate texture data hash. | New textures only |
| `dhash_mip_size` | integer, pixels | `256` | not in sample | Minimum length of the shorter side of the mip used for the dHash. `0` uses the largest mip with uploaded data. A non-zero value picks the smallest mip that still meets the size, with mip 0 as the fallback. The value is not clamped. Only `Texture2D` resources with one array slice and no MSAA have a dHash. | New dHashes only |
| `dhash_allow_rehash` | bool | `false` | not in sample | Recalculates a dHash after the texture changes. Without it, a texture changed after hashing has no dHash. | Yes |
| `recursive_include` | bool or `-1` | `false` | `1` | How `#include` files are found for ShaderFixes HLSL and custom shaders. `1` looks only next to the including file. `0` looks next to the main shader file, then in the game's working directory. `-1` uses the standard D3D include handler; with it, a change in an include file does not renew a cached shader. | Yes |
| `track_region_hashes` | bool | `false` | `0` | Matches a `[TextureOverride]` hash with the part of a vertex or index buffer that a draw uses. Adds vertex and index buffers, and the buffer types that the loaded INI files hash or store from, to `cache_resource_data`. See [resource-data-cache.md](../../graphics/dx11/resource-data-cache.md#track-region-hashes). | Yes |
| `track_texture_updates` | `0`, `1`, `2` | `0` | `0` | `1` updates a texture hash when the game replaces the first mip. `2` turns off hash contamination tracking, which otherwise runs even when `hunting` is `0`. | Yes |
| `track_implicit_index_buffers` | bool | `false` | `0` | Keeps the index buffer known for draws that reuse it. Adds an index buffer bind on each indexed draw that reuses the previous buffer. | Yes |

## Shader cache

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `cache_shaders` | bool | `false` | `0` | Saves compiled ShaderFixes shaders as `.bin` files in `override_directory` and the ShaderRegex cache in `cache_directory`, so later launches skip that work. The ShaderRegex cache needs this on. See [shader-regex-cache.md](../../graphics/dx11/shader-regex-cache.md). | Yes |
| `disable_shader_regex_cache` | bool | `false` | `0` | Turns off the ShaderRegex cache while `cache_shaders` is on. | Yes |
| `shader_cache_read_ahead` | integer, bytes | `131072` | `131072` | Read-ahead size for the regex cache. Negative values become `0` with a warning. Values above `4194304` are clamped with a warning. | Yes |
| `override_directory` | path | none | `ShaderFixes` | Folder for shader fixes. A relative path is under the install directory. Shader fixes load only when this key and `cache_directory` are both set. Without this key, marking saves no shader file or screenshot. | Yes |
| `cache_directory` | path | none | `ShaderCache` | Folder for cached data. A relative path is under the install directory. Two games that run at the same time must not share it. | Yes |

## Resource data and async loading

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `cache_resource_data` | `none` or a list of `vertex_buffer`, `index_buffer`, `constant_buffer`, `shader_resource`, `unordered_access`, `all` | `none` | commented out | Keeps a copy in RAM of the data that the game writes to buffers of the listed types. [`Store`](../../scripting/ini/commands/state.md#store) and [`HashRegion`](../../scripting/ini/resources/resource-metadata.md#hashregionbyte_offset-byte_size) read this copy. See [resource-data-cache.md](../../graphics/dx11/resource-data-cache.md). | Yes |
| `async_resource_load` | bool | `false` | commented out | Loads resources in the background. See [async-loading.md](../../graphics/dx11/async-loading.md). | Yes |
| `async_shader_regex` | bool | `false` | commented out | Runs ShaderRegex work in the background. See [async-loading.md](../../graphics/dx11/async-loading.md). | Yes |
| `async_frame_budget` | integer | `0` | commented out | Maximum number of finished background results applied per frame. The buffers of one INI file count as one result, and so do its textures. `0` is no limit. Negative values become `0` with a warning. | Yes |

## Rendering behavior

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `rasterizer_disable_scissor` | bool | `false` | `0` | Turns off the scissor test in rasterizer states created after the value is set. States created earlier are not changed. | Yes |
| `allow_buffer_resize` | bool | `true` | `1` | Allows buffer resizing. See [buffer-resizing.md](../../scripting/ini/resources/buffer-resizing.md). | Yes |
| `ini_params` | integer | `120` | `120` | Shader resource slot where the `[Constants]` values are bound as a texture. A negative value turns the binding off. Values at or above the slot count become `-1` with a warning. | At the next bind of the texture. Restart to be sure |
| `assemble_signature_comments` | bool | `false` | `1` | Builds the input, output and patch constant signatures of ShaderFixes ASM files from their comments. `0` keeps the signatures of the original shader. ShaderRegex output always uses the comments. | Yes |
| `disassemble_undecipherable_custom_data` | bool | `false` | `1` | Includes undecipherable custom data in the assembly that ShaderRegex patterns see. Exported and marked shaders always include it. | Yes |
| `patch_assembly_cb_offsets` | bool | `false` | `1` | Writes constant buffer offsets as index and component in the comments of disassembled shaders: ShaderRegex input, `export_shaders`, marked shaders and the recompiled ASM of `export_hlsl = 3`. | Yes |

The [deprecated](../../scripting/ini/deprecated.md#old-forms-that-still-work) `disable_scissor` key is read from `[ShaderOverride]` sections, not from `[Rendering]`. It adds a built-in run command to that section and does not change `rasterizer_disable_scissor`.

## Shader export

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `export_hlsl` | `0` to `3` | `0` | `0` | `0` is off. `1` writes the decompiled HLSL to `cache_directory` as `<hash>-<type>_replace.txt`. `2` also adds the original ASM to that file as comments. `3` also adds the recompiled ASM. With a log file open, compile errors are also written to the file as comments. Shaders that ShaderFixes already replaces, that are already exported, or that have a `<hash>-<type>_bad.txt` in `override_directory` are skipped. | New shaders only |
| `export_fixed` | bool | `false` | `0` | Writes shaders patched by ShaderRegex to `cache_directory` as assembly, `<hash>-<type>_regex.txt`. With `export_hlsl = 0` and `recompile_all_vs` on, shaders fixed by the decompiler are written to `override_directory` as HLSL, `<hash>-<type>_replace.txt`. | New shaders only |
| `export_shaders` | bool | `false` | `0` | Writes each shader's disassembly to `cache_directory` as `<hash>-<type>.txt` when the shader is created. Not limited to replaced shaders. | New shaders only |
| `export_binary` | bool | `false` | not in sample | Writes each shader's original bytecode to `cache_directory` as `<hash>-<type>.bin`. If the content differs from an existing file, the name gets an `_N` suffix. | New shaders only |
| `dump_usage` | bool | `false` | `0` | Records shader usage while hunting is on. Writes `ShaderUsage.txt` to the install directory each time something is marked, and to the analysis folder when a frame analysis ends. Adds overhead per draw. See [Frame analysis](../frame-analysis.md). | Yes |

## Decompiler fixes

These keys set values for the shader decompiler. Each row gives the form of the value.
They have an effect only when `export_hlsl` is `1` or more or `recompile_all_vs` is on, and only for shaders that the game creates after the change.

| Key | Value | Effect |
|-----|-------|--------|
| `fix_ZRepair_DepthTexture1`, `fix_ZRepair_DepthTexture2` | texture name, one separator character and a channel letter, e.g. `SceneDepthTexture.x` | Depth texture for the ZRepair fix. The last character is the channel letter and the separator is not checked. A value of one character gives a warning. |
| `fix_ZRepair_ZPosCalc1`, `fix_ZRepair_ZPosCalc2` | expression | Expression for the Z position, e.g. `zTex * MinZ_MaxZRatio.z - MinZ_MaxZRatio.w`. |
| `fix_ZRepair_PositionTexture` | texture name | Texture that holds the world position, as the decompiled shader names it. The decompiler finds the line that samples it (`name.Sample`) and passes the sample to `fix_ZRepair_PositionCalc`. Used only when the shader has no world position of its own. |
| `fix_ZRepair_PositionCalc` | format string with one `%s` | Format string for the position calculation, e.g. `1024 * %s`. The `%s` is replaced with the sampled value of `fix_ZRepair_PositionTexture`, with a `.xyz` swizzle. |
| `fix_ZRepair_Dependencies1`, `fix_ZRepair_Dependencies2` | constant buffer variable names, separated by commas or spaces | Variables the ZRepair fix needs. The fix applies only when all of them are found in the shader's constant buffers. An empty value means no requirement. |
| `fix_ZRepair_DepthTextureHash` | hexadecimal, up to 8 digits, `0x` optional | Hash of the depth buffer. Longer values give a warning and are treated as unset. The DLL binds the matching depth view to pixel shader slot 126 as `InjectedDepthTexture`. Used only when no other source gives the world position. |
| `fix_BackProjectionTransform1`, `fix_BackProjectionTransform2` | three comma-separated names, e.g. `ScreenToTranslatedWorldMatrix._m00,ScreenToTranslatedWorldMatrix._m02,ScreenToTranslatedWorldMatrix._m01` | Components that form the view direction. The name before the first `.` must match a constant buffer variable. |
| `recompile_all_vs` | bool | Recompiles all vertex shaders. Default `false`. The sample has it commented out. |

The `fix_ObjectPosition`, `fix_MatrixOperand`, `fix_InvTransform` and `fix_sv_position` keys are removed.
The DLL logs a notice when one of them has a value, for `fix_sv_position` only when it is not `0`. See [deprecated.md](../../scripting/ini/deprecated.md).

A text key missing from the file is empty. Removing a key clears it on the next reload.

## Directories

A relative path in `override_directory` or `cache_directory` is under the install directory.
An empty value gives a warning, and the folder is not set. Removing the key on a reload also unsets the folder.
A path that is too long is rejected.

`storage_directory` is in the sample file, but nothing in this repo reads it.

## Examples

### Cache shaders and the regex results

```ini
[Rendering]
cache_shaders = 1
shader_cache_read_ahead = 131072
```

### Export HLSL and the original ASM

```ini
[Rendering]
export_hlsl = 2
```

### Load resource data for vertex and index buffers

```ini
[Rendering]
cache_resource_data = vertex_buffer index_buffer
```

## Complete example

```ini
[Rendering]
shader_hash = 3dmigoto
texture_hash = 0
override_directory = ShaderFixes
cache_directory = ShaderCache
cache_shaders = 1
disable_shader_regex_cache = 0
shader_cache_read_ahead = 131072
rasterizer_disable_scissor = 0
track_texture_updates = 0
track_implicit_index_buffers = 0
track_region_hashes = 0
allow_buffer_resize = 1
ini_params = 120
export_hlsl = 0
```
