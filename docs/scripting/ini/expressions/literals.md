# Literals

## Binary Literals

Binary literals use the `0b` prefix followed by `0` and `1` digits.

```ini
global $var = 0b01010111
```

A binary literal can have at most **64** digits. Values are stored as `float32`, so integers above `2^24` (`16,777,216`) may lose precision. See [Integer Precision](operators.md#integer-precision).

Decimal numbers and hexadecimal numbers with a `0x` prefix are also accepted.
