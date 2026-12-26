# CustomShader

Replaces one or more shader stages with compiled shaders, and sets blend, depth, stencil, rasterizer, topology and sampler state. The section runs as a custom shader when another section calls it with `Run = CustomShaderName`.

## Running the section

A section with no command line, such as `Draw`, draws nothing, and the INI read logs `Custom shader has no commands such as Draw or Dispatch, so running it does nothing`. Any command counts, so a section that only binds a texture still draws nothing.

`Run` binds the shaders and the state of the section, runs its commands and then its `post` commands. After that it restores the game's shaders, viewports, render targets, depth target and UAVs, and the states that the section set: blend, depth and stencil, rasterizer, topology and the sampler of pixel shader slot 0.

After the section runs, the `cs-t`, `cs-u` and `cs-cb` slots that it wrote get their old bindings back, after its `post` commands. Textures and buffers of the other stages, such as `ps-t` and `vs-cb`, are not restored, so unbind them in `post` lines, for example `post ps-t100 = null`. A section that binds a resource as an output that is also bound to a compute slot leaves that compute slot empty.

## Shader stages

| Key | Effect |
| --- | --- |
| `vs`, `hs`, `ds`, `gs`, `ps`, `cs` | HLSL file for the vertex, hull, domain, geometry, pixel or compute stage. |
| `flags` | Compile flags for every stage in the section. See [Compile flags](#compile-flags). |

Each file is compiled with the entry point `main` and the model `vs_5_0`, `hs_5_0`, `ds_5_0`, `gs_5_0`, `ps_5_0` or `cs_5_0` that matches its key. The compiler defines the macro for the stage, such as `PIXEL_SHADER` for `ps`, with an empty value. The names are `VERTEX_SHADER`, `HULL_SHADER`, `DOMAIN_SHADER`, `GEOMETRY_SHADER`, `PIXEL_SHADER` and `COMPUTE_SHADER`.

Setting a stage to `null` unbinds that stage while the section runs. It does not compile a file.

If any stage fails to compile, the parser beeps and warns, and the section does nothing. Its state keys and its command list are skipped, so a broken shader does not run.

### File paths

- In the main `d3dx.ini`, a relative path is taken from the 3DMigoto install directory.
- In an included INI file, the parser first looks next to that INI file. If the file is not there, it uses the install directory. It also does so when the first path has more than 259 characters, with the warning `Path is too long (...), trying the DLL folder instead`.
- A file that is not found logs `Shader not found`, and the section is skipped as a compile failure.

With `cache_shaders` on, compiled bytecode is saved next to the HLSL file, as `name.ps_5_0.FLAGS.bin` with `FLAGS` in hexadecimal. A saved file is used even when `cache_shaders` is off, but only when its timestamp matches the HLSL file's timestamp and no file that it includes has changed. With `recursive_include = -1` the included files are not checked. See [Rendering settings](../../../common/settings/rendering.md).

## Compile flags

`flags` is a list of names separated by spaces. The flags apply to every stage in the section. A `flags` value replaces the default `optimization_level3`, so add that name again if you still want it. A name that is not recognised logs a warning.

| Flag | Effect |
| --- | --- |
| `debug` | Adds debug information. |
| `skip_validation` | Skips shader validation. |
| `skip_optimization` | Turns off optimisation. |
| `optimization_level0` to `optimization_level3` | Optimisation level. Level 3 is the default when `flags` is not set. |
| `pack_matrix_row_major`, `pack_matrix_column_major` | Matrix packing order. |
| `partial_precision` | Allows lower floating point precision. |
| `avoid_flow_control`, `prefer_flow_control` | Hint to avoid or prefer branches. |
| `no_preshader` | Turns off preshaders. |
| `enable_strictness` | Rejects legacy syntax. |
| `enable_backwards_compatibility` | Accepts legacy syntax. |
| `ieee_strictness` | Uses IEEE rules for floating point. |
| `force_vs_software_no_opt`, `force_ps_software_no_opt` | Compiles the vertex or pixel shader for the next highest shader profile, with debugging on and optimisation off. |
| `warnings_are_errors` | Treats compiler warnings as errors. |
| `resources_may_alias`, `enable_unbounded_descriptor_tables`, `all_resources_bound` | Need d3dcompiler_47. Other versions ignore them. |

## Other keys

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `max_executions_per_frame` | Integer | 0 | Limit on how often the section runs in one frame. 0 means no limit. See [Command Lists](../command-lists/README.md). |

## Blend state

| Key | Values | Effect |
| --- | --- | --- |
| `blend` | `op src dst` or `disable` | Blend operation and factors for the colour channels. Without an index, it applies to every render target. |
| `alpha` | `op src dst` | Blend operation and factors for the alpha channel. With `blend = disable` it has no effect and gives a warning. |
| `mask` | Hexadecimal write mask | Colour channels that can be written, on every render target. Works without `blend` and with `blend = disable`. Default all channels. |
| `blend[0-7]`, `alpha[0-7]`, `mask[0-7]` | Same as above | Settings for one render target. |
| `alpha_to_coverage` | Boolean | Alpha to coverage. Default `false`. |
| `sample_mask` | Hexadecimal | Sample mask. Default `0xffffffff`. |
| `blend_factor[0-3]` | Float | Blend factor for each component. Default `0.0`. |
| `blend_state_merge` | Boolean | Merges the blend keys with the game's state. See [Merge keys](#merge-keys). |

Setting `blend`, `alpha` or `mask` turns blending on for the render targets it applies to. `blend = disable` turns it off, and a `mask` on its own does not turn it on again. A key with an index overrides the key without one for that render target.

Operations: `ADD`, `SUBTRACT`, `REV_SUBTRACT`, `MIN`, `MAX`. The `D3D11_BLEND_OP_` prefix is optional.

Factors: `ZERO`, `ONE`, `SRC_COLOR`, `INV_SRC_COLOR`, `SRC_ALPHA`, `INV_SRC_ALPHA`, `DEST_ALPHA`, `INV_DEST_ALPHA`, `DEST_COLOR`, `INV_DEST_COLOR`, `SRC_ALPHA_SAT`, `BLEND_FACTOR`, `INV_BLEND_FACTOR`, `SRC1_COLOR`, `INV_SRC1_COLOR`, `SRC1_ALPHA`, `INV_SRC1_ALPHA`. The `D3D11_BLEND_` prefix is optional.

## Depth and stencil state

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `depth_enable` | Boolean | `true` | Depth test on or off. |
| `depth_write_mask` | `ZERO`, `ALL` | `ALL` | Whether depth values are written. |
| `depth_func` | Comparison function | `LESS` | Depth comparison. |
| `stencil_enable` | Boolean | `false` | Stencil test on or off. |
| `stencil_read_mask`, `stencil_write_mask` | Hexadecimal | `0xff` | Stencil masks. |
| `stencil_front`, `stencil_back` | `func pass depth_fail stencil_fail` | `ALWAYS KEEP KEEP KEEP` | Stencil settings for front or back faces. |
| `stencil_ref` | Integer | 0 | Stencil reference value. |
| `depth_stencil_state_merge` | Boolean | `false` | Merges the depth and stencil keys with the game's state. See [Merge keys](#merge-keys). |

The `D3D11_DEPTH_WRITE_MASK_` prefix of `depth_write_mask` values is optional.

Comparison functions: `NEVER`, `LESS`, `EQUAL`, `LESS_EQUAL`, `GREATER`, `NOT_EQUAL`, `GREATER_EQUAL`, `ALWAYS`. The `D3D11_COMPARISON_` prefix is optional.

Stencil operations: `KEEP`, `ZERO`, `REPLACE`, `INCR_SAT`, `DECR_SAT`, `INVERT`, `INCR`, `DECR`. The `D3D11_STENCIL_OP_` prefix is optional.

## Rasterizer state

| Key | Values | Default | Effect |
| --- | --- | --- | --- |
| `fill` | `WIREFRAME`, `SOLID` | `SOLID` | Fill mode. |
| `cull` | `NONE`, `FRONT`, `BACK` | `BACK` | Faces to discard. |
| `front` | `Clockwise`, `CounterClockwise` | `Clockwise` | Winding order of front faces. |
| `depth_bias` | Integer | 0 | Depth bias. |
| `depth_bias_clamp` | Float | 0 | Maximum depth bias. |
| `slope_scaled_depth_bias` | Float | 0 | Slope scaled depth bias. |
| `depth_clip_enable` | Boolean | `true` | Depth clipping. |
| `scissor_enable` | Boolean | `false` | Scissor test. |
| `multisample_enable` | Boolean | `false` | Multisample rasterization. |
| `antialiased_line_enable` | Boolean | `false` | Antialiased lines. |
| `rasterizer_state_merge` | Boolean | `false` | Merges the rasterizer keys with the game's state. See [Merge keys](#merge-keys). |

The `D3D11_FILL_` and `D3D11_CULL_` prefixes are optional.

An unknown name in a state key logs a warning and keeps the default: `Unrecognised Enum` for a key with one value, such as `depth_func` or `cull`, and `Unrecognised` with the word for a `blend`, `alpha`, `stencil_front` or `stencil_back` line. In such a line only the unknown word keeps its default. A line with too few words logs `Unrecognised` with the whole line and keeps the default operations.

## Topology

`topology` sets the primitive topology. Values: `POINT_LIST`, `LINE_LIST`, `LINE_STRIP`, `TRIANGLE_LIST`, `TRIANGLE_STRIP`, `LINE_LIST_ADJ`, `LINE_STRIP_ADJ`, `TRIANGLE_LIST_ADJ`, `TRIANGLE_STRIP_ADJ`, and `1_CONTROL_POINT_PATCH_LIST` to `32_CONTROL_POINT_PATCH_LIST`. The `D3D11_PRIMITIVE_TOPOLOGY_` prefix is optional.

Without `topology`, the game's topology is unchanged. An unknown value, `UNDEFINED` included, logs `Unrecognised primitive topology` and also leaves it unchanged. Topology has no merge key.

## Sampler

`sampler` sets sampler state for pixel shader slot 0 only. Other slots are not changed.

| Value | Filter | Other settings |
| --- | --- | --- |
| `point_filter` | Comparison, minimum linear, magnification and mip point | Clamp addressing, max anisotropy 1 |
| `linear_filter` | Comparison, linear minimum, magnification and mip | Clamp addressing, max anisotropy 1 |
| `anisotropic_filter` | Comparison, anisotropic | Clamp addressing, max anisotropy 16 |
| `null` | None, the game's sampler is kept | |

The three filters use the comparison function `ALWAYS`, a LOD range of 0 to 1, so mip levels above 1 are not sampled. An unrecognised value logs `Unknown sampler` and sets nothing. If `sampler` is not set, the game's sampler is kept.

## Merge keys

The three `*_merge` keys change how a state group combines with the game's state. Each defaults to `false`.

- A key set in the section uses the value from the section.
- A key not set in the section keeps the value the game has bound when the custom shader runs.
- Without a merge key, keys not set in the section use the defaults in the tables above, as long as the section sets at least one key of the group. If it sets none, the game's state for the group is kept.

The keys and the groups they affect:

- `blend_state_merge`: `blend`, `alpha`, `mask`, `alpha_to_coverage`, `sample_mask` and `blend_factor[0-3]`.
- `depth_stencil_state_merge`: the keys in the depth and stencil table.
- `rasterizer_state_merge`: the keys in the rasterizer table.

## States that fail

If Direct3D cannot create the blend, depth stencil, rasterizer or sampler state of a section, the game's state stays bound. The rest of the section still applies. The overlay shows `Failed to create the <state> state` once per section, so it names only the first state that failed.

## Examples

Minimal: the game's draw call, repeated with another pixel shader.

```ini
[CustomShaderPlain]
ps = plain.hlsl
Draw = from_caller
```

Realistic: a pixel shader that adds its colour on top of the target, with depth testing and back-face culling turned off.

```ini
[CustomShaderSoftAdd]
ps = soft_add.hlsl
blend = ADD ONE ONE
alpha = ADD ONE ONE
depth_enable = false
cull = NONE
Draw = from_caller
```

- `ps = soft_add.hlsl` compiles the pixel shader from the file in the 3DMigoto install directory.
- `blend = ADD ONE ONE` adds the shader's colour to the render target without scaling it.
- `alpha = ADD ONE ONE` does the same for alpha.
- `depth_enable = false` and `cull = NONE` turn off depth testing and back-face culling, so the effect draws on top of the scene.
- `Draw = from_caller` repeats the game's draw call with this shader and state.

The section runs when another section calls `Run = CustomShaderSoftAdd`.

The HLSL file for that section:

```hlsl
// soft_add.hlsl
float4 main() : SV_Target
{
	return float4(0.25, 0.2, 0.15, 1.0);
}
```

- `main` is the entry point the parser compiles.
- `: SV_Target` makes the return value the colour for render target 0.
- The function takes no input, so the file does not depend on the game's vertex shader outputs.
- `float4(0.25, 0.2, 0.15, 1.0)` is the colour that `ADD ONE ONE` adds to the target.
