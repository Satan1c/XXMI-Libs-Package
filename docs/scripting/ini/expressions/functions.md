# Functions

Expressions support a set of HLSL-style unary functions. Each function takes one argument in required `()`, which gives unambiguous parsing. Function behavior follows the corresponding HLSL functions where an equivalent exists.

The `(` must follow the name directly: `sin($x)`, not `sin ($x)`. Function names are not case-sensitive.

Input outside the domain does not log anything: `sqrt`, `rsqrt`, `log` and `log2` of a negative number, and `asin` and `acos` outside `[-1, 1]`, give `nan`. `log(0)` and `log2(0)` are `-inf` and `rsqrt(0)` is `inf`. `sign(nan)` and `saturate(nan)` are `0`.

## Bit Operations

* [`countbits`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/countbits) - counts the set bits in the input, after it is converted to an unsigned 32-bit integer. A negative value keeps its two's complement bits, so `countbits(-1)` is `32`. A value below -2147483648 or above 4294967295 is limited to that bound.

## Trigonometry

* [`sin`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-sin) - returns the sine of the input value.
* [`cos`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-cos) - returns the cosine of the input value.
* [`tan`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-tan) - returns the tangent of the input value.
* [`asin`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-asin) - returns the arcsine of the input value.
* [`acos`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-acos) - returns the arccosine of the input value.
* [`atan`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-atan) - returns the arctangent of the input value.

## Numeric Helpers

* [`abs`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-abs) - returns the absolute value of the input.
* [`sign`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-sign) - returns the sign of the input value.
* [`ceil`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-ceil) - rounds the input value up to the nearest integer.
* [`floor`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-floor) - rounds the input value down to the nearest integer.
* [`trunc`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-trunc) - truncates the fractional portion of the input value.
* [`round`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-round) - rounds the input value to the nearest integer. Halves round away from zero, so `round(2.5)` is `3`. HLSL rounds halves to even.
* [`frac`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-frac) - returns the value minus its `floor`, so `frac(-1.25)` is `0.75`.

## Roots

* [`sqrt`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-sqrt) - returns the square root of the input value.
* [`rsqrt`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-rsqrt) - returns the reciprocal square root of the input value.

## Exponential and Logarithmic

* [`exp`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-exp) - returns the base-e exponential of the input value.
* [`exp2`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-exp2) - returns the base-2 exponential of the input value.
* [`log`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-log) - returns the natural logarithm of the input value.
* [`log2`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-log2) - returns the base-2 logarithm of the input value.

## Clamping

* [`saturate`](https://learn.microsoft.com/en-us/windows/win32/direct3dhlsl/dx-graphics-hlsl-saturate) - clamps the input value to the range `[0, 1]`.

## Procedural Functions

### `random`

`random($max)` generates a pseudo-random **floating-point (`float`) value**. The argument is required and specifies the maximum magnitude of the generated result.

* For a positive `$max`, the result is in the range `[0.0f, $max)`.
* For a negative `$max`, the result is in the range `($max, 0.0f]`.
* The supplied maximum value is never returned.
* `random(0)` returns `0.0f`.

Each evaluation gives a new value. In a numeric setting and in the `condition` of a file, the value is drawn once, when the INI loads. The seed uses the frame number, the system tick count and a call counter.

Example:

```ini
$offset = random(10)
$offset = random(-10)
```

## Example

```ini
[Constants]
; 5 is 101 in binary, so $bits is 2.
global $bits = countbits(5)
; $size is 2.5.
global $size = abs(-2.5)
; $sign is -1.
global $sign = sign(-3)
; $ceiling is 2.
global $ceiling = ceil(1.2)
; $floor is 1.
global $floor = floor(1.8)
; $truncated is -1.
global $truncated = trunc(-1.8)
; $fraction is 0.25.
global $fraction = frac(1.25)
; $root is 4.
global $root = sqrt(16)
; $level is 1.
global $level = saturate(1.5)
; $power is 8.
global $power = exp2(3)
; $log is 3.
global $log = log2(8)
```
