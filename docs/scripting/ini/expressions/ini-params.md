# Indexed IniParams

IniParams are stored as rows of four floats in `x, y, z, w` order. `param[index]` counts individual floats across rows. `x[index]`, `y[index]`, `z[index]` and `w[index]` count rows and select one component. The existing names still work. For example, `param[5]`, `y[1]` and `y1` address the same value. Rows go from `0` to `16383`. `x` is the same as `x0`. The names are not case-sensitive.

```ini
[Constants]
global $object_row = 1
global $weight = 0.5
global $weight_index = 5
global $previous
global $default_weight = 1
param[0:5] = 0

[CommandListUpdateWeights]
y[$object_row] = $weight
$previous = param[$weight_index]
x[2:4] = $default_weight
```

On the left of an assignment, `[first:last]` fills both endpoints and every index between them with the result of one evaluation. `param[0:5]` fills `x0` through `y1` in two rows. `x[2:4]` fills `x2`, `x3` and `x4`. In expressions, use a single index to read a value.

If the value is a single [pool variable range](../pools/variables.md#copy-a-range), each index gets the pool variable at the same position instead:

```ini
param[208:223] = $PoolFoo[0:15]
```

Here `param[208]` gets `$PoolFoo[0]` and `param[209]` gets `$PoolFoo[1]`. Each `param` index is one float, so these 16 values fill rows 52 to 55. `x[2:4] = $PoolFoo[0:2]` writes one component, with one row per pool variable. Both ranges must have the same size, otherwise a warning is logged and no IniParam changes. Compound operators do not accept a pool variable range.

Compound operators work on indexed targets. `x[1] += 2` adds to one element, and `param[0:5] *= 2` evaluates the right hand side once and applies the operator to each element of the range.

Literal indices and bounds reserve their rows when the INI loads. To use runtime indices or bounds, reserve enough rows with a literal assignment, as in `[Constants]` above. A reversed literal range, such as `x[4:2]`, is rejected when the INI loads. Nonnegative fractional indices truncate to integers. Out-of-bounds indices and runtime ranges that come out reversed log a warning once and skip the entire write. An out-of-bounds read logs a warning once and evaluates to zero. If it occurs while evaluating an IniParam assignment, the write is skipped.
