# Shader Operands

`vs`, `hs`, `ds`, `gs`, `ps` and `cs` name the shader that is bound to a stage. On its own, the name reads the shader's `filter_index`. With a member, such as `ps->srv_type(0)`, it reads what the shader declares.

Use them inside command lists.

## Value

| Shader bound to the stage | Value |
| --- | --- |
| None | `-0.0`. It equals `0` in a comparison. |
| A shader that no `[ShaderOverride]` or `[ShaderRegex]` section matches | `0` |
| A shader that a section matches, without `filter_index` | `1` |
| A shader that a section matches, with `filter_index` | The value of `filter_index` |

`filter_index` is a key of [ShaderOverride](../sections/shader-override.md) and [ShaderRegex](../sections/shader-regex.md) sections. The `filter_index` of a `[TextureOverride]` is read from a resource slot instead. See [Filter Index](../filters/filter-declaration.md#filter-index).

A `[ShaderRegex]` section with no command lines and no `filter_index` does not count as a match here. When both kinds of section set `filter_index` for a shader, the one from `[ShaderOverride]` is used.

Minimal:

```ini
[ShaderOverrideHair]
hash = 0123456789abcdef
filter_index = 3

[ResourceHairRed]
filename = HairRed.dds

[TextureOverrideHairMesh]
hash = 1234abcd
if ps == 3
    ps-t0 = ref ResourceHairRed
endif
```

The mesh gets the new texture only in draws that use the pixel shader with `filter_index = 3`.

## Members

The members read the constant buffer (`cb`) and shader resource (`srv`, the `t` slots) declarations in the shader's bytecode. They do not look at what is bound to the slots. The declarations come from the game's original shader, not from a replacement or a `[ShaderRegex]` patch.

| Member | Value | Slot not declared |
| --- | --- | --- |
| `->cb_type(slot)` | `1` when the shader reads the buffer with fixed indexes, `2` when it computes the index. | `0` |
| `->cb_size(slot)` | Declared size in 16-byte constants. `dcl_constantbuffer cb0[4]` reads `4`. | `-1` |
| `->srv_type(slot)` | `1` for a texture or typed buffer, `2` for a structured buffer, `3` for a raw buffer. | `0` |
| `->srv_stride(slot)` | Stride of a structured buffer in bytes. `0` for the other types. | `-1` |
| `->srv_dimension(slot)` | Dimension, from the table below. | `-1` |

| Member | Value | No slot declared |
| --- | --- | --- |
| `->cb_slot_count`, `->srv_slot_count` | Number of declared slots. | `0` |
| `->cb_first_slot`, `->srv_first_slot` | Lowest declared slot. | `-1` |
| `->cb_last_slot`, `->srv_last_slot` | Highest declared slot. | `-1` |
| `->cb_mask`, `->srv_mask` | Unsupported. They parse, but always read `0`. | `0` |

Every member reads `-0.0` when no shader is bound to the stage, and `0` when the DLL has no declarations stored for the shader.

`slot` is an expression, and its fraction is dropped. Constant buffer slots go from `0` to `13`, and shader resource slots from `0` to `127`. Any other slot reads `-1` and shows the warning `Shader slot out of range` once.

### Dimensions

`->srv_dimension(slot)` returns a `D3D_SRV_DIMENSION` number:

| Value | Dimension |
| --- | --- |
| `1` | Typed or structured buffer |
| `2`, `3` | 1D texture, 1D texture array |
| `4`, `5` | 2D texture, 2D texture array |
| `6`, `7` | Multisampled 2D texture, multisampled 2D texture array |
| `8` | 3D texture |
| `9`, `10` | Cube texture, cube texture array |
| `11` | Raw buffer |

### Example

Realistic: a mesh is drawn in several passes, and only some of their pixel shaders read a normal map from `ps-t2`.

```ini
[ResourceBodyNormal]
filename = BodyNormal.dds

[TextureOverrideBodyMesh]
hash = 1234abcd
; 4 is a 2D texture.
if ps->srv_dimension(2) == 4 && ps->cb_size(0) >= 16
    ps-t2 = ref ResourceBodyNormal
endif
```

- `ps->srv_dimension(2) == 4` is false for a shader that does not declare `t2`, and for a pass with no pixel shader.
- `ps->cb_size(0) >= 16` leaves out shaders whose `cb0` is smaller than 16 constants.

[Custom Textures Filtering](../examples/custom-textures-filtering.md) uses `ps->srv_first_slot`, `ps->srv_last_slot` and `ps->srv_type(slot)` to walk the texture slots of a shader.
