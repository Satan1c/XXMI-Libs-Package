# Input Layouts

**XXMI DLL** provides setters for overriding vertex input-layout elements.

An override applies to the draw call that the command list runs for, and to a `Draw` command later in the same list. The original layout is restored after the game's draw. On a `post` line it affects only a `Draw` command after it. If D3D11 rejects the changed layout, the overlay shows `Failed to create modified InputLayout` and the original one is used.

An input-layout element is identified by its semantic name and semantic index. Its DXGI format and aligned byte offset have separate setters. A format of a different size also moves the later elements of the same vertex buffer slot by the size difference, so they stay packed after the changed element. The vertex stride is not changed.

These overrides affect how the input assembler interprets vertex data. See [D3D11_INPUT_ELEMENT_DESC](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ns-d3d11-d3d11_input_element_desc) for the corresponding D3D11 input-layout structure.

If no input layout has the element in that slot, the line changes nothing. After 300 frames without a match, the overlay shows a warning with the element, the slot and the section.

## Rules

- The target is a vertex buffer slot with a literal number, such as `vb0`. `vb[$i]` and other targets are rejected with `Unrecognised entry`.
- An element is changed when its semantic name, semantic index and input slot all match.
- The semantic name can hold letters, digits and `_`, up to 256 characters. Its case does not matter.
- `$index` is an expression that is evaluated on each run. A fraction is dropped.
- The format is a DXGI format name, with or without `DXGI_FORMAT_`, or its decimal number. It cannot be an expression. An unknown name logs `Unknown format "<value>"`. `UNKNOWN` and `0` change nothing.
- The offset is a number, not an expression. A fraction is dropped.
- The setters cannot be read back in an expression.

## Element Format

### `ElementFormat(SEMANTIC_NAME, $index)`

Overrides the DXGI format of a vertex input element. Input slot is derived from pipeline slot token.

`SEMANTIC_NAME` identifies the HLSL semantic associated with the element, while `$index` specifies its semantic index. See [HLSL Semantics](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-semantics) for more information about semantics and semantic indices.

```ini
vb0->ElementFormat(BLENDINDICES, 0) = R16G16B16A16_UINT
```

This overrides the format of the `BLENDINDICES0` element with `R16G16B16A16_UINT`.

The format corresponds to the `Format` field of the D3D11 input-element description. See [DXGI_FORMAT](https://learn.microsoft.com/en-us/windows/win32/api/dxgiformat/ne-dxgiformat-dxgi_format).

## Element Offset

### `ElementOffset(SEMANTIC_NAME, $index)`

Overrides the aligned byte offset of a vertex input element.

The offset is specified in bytes and corresponds to the `AlignedByteOffset` field of the D3D11 input-element description. It must be `0` or more; a negative value rejects the line with the warning `ElementOffset needs a byte offset of 0 or more`.

```ini
vb0->ElementOffset(BLENDWEIGHTS, 0) = 8
```

This overrides the offset of the `BLENDWEIGHTS0` element to `8` bytes from the beginning of the vertex.
