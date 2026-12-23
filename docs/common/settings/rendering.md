# Rendering settings

These keys are in the `[Rendering]` section.
The Sample column shows the value in the sample `d3dx.ini`, and `not in sample` marks keys the file does not set.

## Shader and texture hashing

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `shader_hash` | `3dmigoto`, `embedded`, `bytecode` | `3dmigoto` | `3dmigoto` | Hash method used to name shaders. | New shaders only |
| `texture_hash` | integer | `0` | `0` | Non-zero selects the accurate texture data hash. | New textures only |
| `dhash_mip_size` | integer, pixels | `256` | not in sample | Minimum length of the shorter side of the mip used for the dHash. `0` uses the largest mip with uploaded data. A non-zero value picks the smallest mip that still meets the size, with mip 0 as the fallback. The value is not clamped. | Yes |
| `dhash_allow_rehash` | bool | `false` | not in sample | Recalculates a dHash after the texture changes. Without it, a texture changed after hashing has no dHash. | Yes |
| `recursive_include` | bool or `-1` | `false` | `1` | Non-zero enables recursive lookup of shader includes for hunting. `-1` selects the standard D3D include handler for custom shaders. | Yes |
| `track_region_hashes` | bool | `false` | `0` | Matches a `[TextureOverride]` hash with the part of a vertex or index buffer that a draw uses. Adds the buffer types that the loaded INI files hash or store from to `cache_resource_data`. See [resource-data-cache.md](../../graphics/dx11/resource-data-cache.md#track-region-hashes). | Yes |
| `track_texture_updates` | `0`, `1`, `2` | `0` | `0` | `1` updates a texture hash when the game replaces the first mip. `2` turns off hash contamination tracking in hunting. | Yes |
| `track_implicit_index_buffers` | bool | `false` | `0` | Keeps the index buffer known for draws that reuse it. Adds an index buffer bind on each indexed draw that reuses the previous buffer. | Yes |

## Shader cache

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `cache_shaders` | bool | `false` | `0` | Caches shader work in `cache_directory` so later launches skip it. The ShaderRegex cache needs this on. See [shader-regex-cache.md](../../graphics/dx11/shader-regex-cache.md). | Yes |
| `disable_shader_regex_cache` | bool | `false` | `0` | Turns off the ShaderRegex cache while `cache_shaders` is on. | Yes |
| `shader_cache_read_ahead` | integer, bytes | `131072` | `131072` | Read-ahead size for the regex cache. Negative values become `0`. Values above `4194304` are clamped with a warning. | Yes |
| `override_directory` | path | `ShaderFixes` | `ShaderFixes` | Folder for shader fixes. A relative path is under the install directory. | Yes |
| `cache_directory` | path | `ShaderCache` | `ShaderCache` | Folder for cached data. A relative path is under the install directory. | Yes |

## Resource data and async loading

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `cache_resource_data` | `none` or a list of `vertex_buffer`, `index_buffer`, `constant_buffer`, `shader_resource`, `unordered_access`, `all` | `none` | commented out | Keeps a copy in RAM of the data that the game writes to buffers of the listed types. [`Store`](../../scripting/ini/commands/state.md#store) and [`HashRegion`](../../scripting/ini/resources/resource-metadata.md#hashregionbyte_offset-byte_size) read this copy. See [resource-data-cache.md](../../graphics/dx11/resource-data-cache.md). | Yes |
| `async_resource_load` | bool | `false` | commented out | Loads resources in the background. See [async-loading.md](../../graphics/dx11/async-loading.md). | Yes |
| `async_shader_regex` | bool | `false` | commented out | Runs ShaderRegex work in the background. See [async-loading.md](../../graphics/dx11/async-loading.md). | Yes |
| `async_frame_budget` | integer | `0` | commented out | Maximum number of finished background results applied per frame. `0` is no limit. Negative values become `0`. | Yes |

## Rendering behavior

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `rasterizer_disable_scissor` | bool | `false` | `0` | Turns off the scissor test in rasterizer states created after the value is set. States created earlier are not changed. | Yes |
| `allow_buffer_resize` | bool | `true` | `1` | Allows buffer resizing. See [buffer-resizing.md](../../scripting/ini/resources/buffer-resizing.md). | Yes |
| `ini_params` | integer | `120` | `120` | Shader resource slot where the `[Constants]` values are bound as a texture. `-1` turns the binding off. Values at or above the slot count become `-1` with a warning. | At the next bind of the texture. Restart to be sure |
| `assemble_signature_comments` | bool | `false` | `1` | Reads signature comments when assembling ASM shaders. | Yes |
| `disassemble_undecipherable_custom_data` | bool | `false` | `1` | Controls disassembly of custom data the decoder cannot read. | Yes |
| `patch_assembly_cb_offsets` | bool | `false` | `1` | Patches constant buffer offsets in assembly shaders. | Yes |

The [deprecated](../../scripting/ini/deprecated.md#old-forms-that-still-work) `disable_scissor` key is read from `[ShaderOverride]` sections, not from `[Rendering]`. It adds a built-in run command to that section and does not change `rasterizer_disable_scissor`.

## Shader export

| Key | Values | Default | Sample | Effect | Reload |
|-----|--------|---------|--------|--------|--------|
| `export_hlsl` | `0` to `3` | `0` | `0` | `0` is off. `1` writes the decompiled HLSL to `cache_directory` as `<hash>-<type>_replace.txt`. `2` also adds the original ASM to that file as comments. `3` also adds the recompiled ASM. | New shaders only |
| `export_fixed` | bool | `false` | `0` | Exports fixed assembly. | New shaders only |
| `export_shaders` | bool | `false` | `0` | Writes each shader's disassembly to `cache_directory` as `<hash>-<type>.txt` when the shader is created. Not limited to replaced shaders. | New shaders only |
| `export_binary` | bool | `false` | `0` | Writes each shader's original bytecode to `cache_directory` as `<hash>-<type>.bin`. If the content differs from an existing file, the name gets an `_N` suffix. | New shaders only |
| `dump_usage` | bool | `false` | `0` | Records shader usage. Writes `ShaderUsage.txt` to the analysis folder when a frame analysis ends. Adds overhead per draw. See [Frame analysis](../frame-analysis.md). | Yes |

## Decompiler fixes

These keys set values for the shader decompiler. Each row gives the form of the value.

| Key | Value | Effect |
|-----|-------|--------|
| `fix_ZRepair_DepthTexture1`, `fix_ZRepair_DepthTexture2` | texture name, one separator character and a channel letter, e.g. `SceneDepthTexture.x` | Depth texture for the ZRepair fix. The last character is the channel letter and the separator is not checked. A value shorter than two characters gives a warning. |
| `fix_ZRepair_ZPosCalc1`, `fix_ZRepair_ZPosCalc2` | expression | Expression for the Z position, e.g. `zTex * MinZ_MaxZRatio.z - MinZ_MaxZRatio.w`. |
| `fix_ZRepair_PositionTexture` | texture name | Texture that holds the world position, as the decompiled shader names it. The decompiler finds the line that samples it (`name.Sample`) and passes the sample to `fix_ZRepair_PositionCalc`. Used only when the shader has no world position of its own. |
| `fix_ZRepair_PositionCalc` | format string with one `%s` | Format string for the position calculation, e.g. `1024 * %s`. The `%s` is replaced with the sampled value of `fix_ZRepair_PositionTexture`, with a `.xyz` swizzle. |
| `fix_ZRepair_Dependencies1`, `fix_ZRepair_Dependencies2` | constant buffer variable names, separated by commas or spaces | Variables the ZRepair fix needs. The fix applies only when all of them are found in the shader's constant buffers. An empty value means no requirement. |
| `fix_ZRepair_DepthTextureHash` | 8 hexadecimal digits | Hash of the depth buffer. The DLL binds the matching depth view to pixel shader slot 126 as `InjectedDepthTexture`. |
| `fix_BackProjectionTransform1`, `fix_BackProjectionTransform2` | three comma-separated names, e.g. `ScreenToTranslatedWorldMatrix._m00,ScreenToTranslatedWorldMatrix._m02,ScreenToTranslatedWorldMatrix._m01` | Components that form the view direction. The name before the first `.` must match a constant buffer variable. |
| `fix_ObjectPosition1`, `fix_ObjectPosition2` | part of a constant buffer variable name | Object position variable. The decompiler uses the first variable whose name contains the value. For `fix_ObjectPosition1`, it adds a stereo offset to each assignment that reads the variable with a three-letter swizzle such as `.xyz`. |
| `fix_ObjectPosition1Multiplier`, `fix_ObjectPosition2Multiplier` | three comma-separated values, e.g. `1, (stereoScreenRes.x/stereoScreenRes.y)*0.5, -0.5` | Multiplier for the matching offset. Default `1,1,1`. |
| `fix_MatrixOperand1` | variable name | Constant buffer variable used as the matrix operand. |
| `fix_MatrixOperand1Multiplier` | three comma-separated values | Multiplier for the matrix operand. Default `1,1,1`. |
| `fix_InvTransform` | variable names, separated by commas or spaces | Matrices to invert in the decompiled shader. |
| `fix_sv_position` | bool | Enables the SV_Position fix on vertex shaders. Default `false`. |
| `recompile_all_vs` | bool | Recompiles all vertex shaders. Default `false`. The sample has it commented out. |

The text keys in the table are set only when present in the file.

## Directories

A relative path in `override_directory` or `cache_directory` is under the install directory.
An empty value gives a warning and is ignored.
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
