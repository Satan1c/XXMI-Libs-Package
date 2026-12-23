# Operators

## Precedence

Operators bind in this order, tightest first. Operators on the same row have the same precedence.

| Operators | Meaning |
| --- | --- |
| `!`, `~`, unary `-`, unary `+`, functions | Unary. Functions are read only when followed by `(`. |
| `**` | Power. Right-associative and looser than unary operators, so `4**-2` is valid. |
| `*`, `/`, `//`, `%` | Multiplication, division, floor division and remainder. |
| `+`, `-` | Addition and subtraction. |
| `<<`, `>>` | Bit shifts. |
| `<`, `<=`, `>`, `>=` | Relational. |
| `==`, `!=`, `===`, `!==` | Equality. `===` and `!==` compare bit patterns, so `-0.0` and `0.0` differ. |
| `&` | Bitwise AND. |
| `^` | Bitwise XOR. |
| `\|` | Bitwise OR. |
| `&&` | Logical AND. |
| `\|\|` | Logical OR. |

Parentheses override the order. `++` and `--` are not operators.

## Limitations

INI expression operands are represented as floating-point values. Before being processed by bitwise or bitshift operators, operands are implicitly converted to signed integers.

### Integer Conversion

Fractional values are truncated during conversion.

For example:

```
1.1 → 1
-1.9 → -1
```

### Integer Precision

Integer precision is limited by the underlying IEEE-754 single-precision (`float`) representation.

All integers up to `2^24` (`16,777,216`) are represented exactly. Above this value, not every integer can be represented exactly, so integer values may lose precision.

Keep bitwise and bitshift operands within the exact range. Flags in bits `0` through `23` are always exact. Bit 24 alone is also exact, but a value that combines bit 24 with other bits can lose precision.

See [Binary Flags](../examples/binary-flags.md) for a practical example.

## Bitwise Operators

The following bitwise operators are supported:

| Operator | Operation |
| --- | --- |
| `~` | NOT |
| `&` | AND |
| `^` | XOR |
| `\|` | OR |

## Bitshift Operators

| Operator | Operation   |
| -------- | ----------- |
| `<<`     | Left shift  |
| `>>`     | Right shift |

## Compound Assignment Operators

Any binary operator can be combined with `=` to apply it to the current value of the target:

```ini
$x += 1      ; $x = ($x) + (1)
$x *= 2 + 3  ; $x = ($x) * (2 + 3)
x0 |= 4      ; x0 = (x0) | (4)
```

Supported operators: `+=`, `-=`, `*=`, `/=`, `//=`, `%=`, `**=`, `<<=`, `>>=`, `&=`, `|=`, `^=`, `&&=` and `||=`.

The right-hand side is evaluated as a whole before the operator is applied. The target can be an INI variable, a pool variable or an IniParam, and the `pre` and `post` keywords are accepted.

Compound assignments are parsed into the same expression as the equivalent plain assignment, so they have no runtime overhead. The frame analysis log shows the line as written.
