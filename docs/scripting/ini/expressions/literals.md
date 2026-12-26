# Literals

## Binary Literals

Binary literals use the `0b` prefix followed by `0` and `1` digits.

```ini
global $var = 0b01010111
```

A binary literal can have at most **64** digits. Values are stored as `float32`, so integers above `2^24` (`16,777,216`) may lose precision. See [Integer Precision](operators.md#integer-precision).

Decimal numbers can have an exponent (`1e-3`) and can start with a point (`.5`). Hexadecimal numbers use a `0x` prefix.

`inf` (or `infinity`) and `nan` are infinity and not-a-number, in any letter case. `-inf` is negative infinity.

## D3D11_BIND_FLAGS Enum Literals

D3D11 bind flags literals use the `D3D11_BIND_` prefix and evaluate to the corresponding integer value from the [D3D11_BIND_FLAG Enumeration](https://learn.microsoft.com/en-us/windows/win32/api/d3d11/ne-d3d11-d3d11_bind_flag). The names are not case-sensitive. An unknown name rejects the line.

They are particularly useful with the [->BindFlags getter](../resources/resource-metadata.md#bindflags):

```ini
$is_render_target = ps-t0->BindFlags & D3D11_BIND_RENDER_TARGET
```

## DXGI_FORMAT Enum Literals

DXGI format literals use the `DXGI_FORMAT_` prefix and evaluate to the corresponding integer value from the [DXGI_FORMAT Enumeration](https://learn.microsoft.com/en-us/windows/win32/api/dxgiformat/ne-dxgiformat-dxgi_format). The names are not case-sensitive. Formats from `DXGI_FORMAT_UNKNOWN` (0) to `DXGI_FORMAT_B4G4R4A4_UNORM` (115) are known. An unknown name rejects the line.

They are particularly useful with the [->Format getter](../resources/resource-metadata.md#format):

```ini
$format_matches = ps-t0->Format == DXGI_FORMAT_R32G32B32A32_FLOAT
```
