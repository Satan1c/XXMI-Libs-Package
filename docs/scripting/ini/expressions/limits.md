# Limits

Expressions, pools, paths, IniParams and INI values have fixed limits. Going past one logs a warning or rejects the line, as listed below. The number of IniParams also has a recommended maximum.

## Expression Tokens

An expression can have at most **512** tokens. Each token counts, and index expressions such as the one in `$PoolFoo[...]` count towards the same total as the outer expression.

## Expression Nesting

Expressions can nest at most **16** levels deep. The outer expression is one level, and each index expression inside it adds one.

```ini
[PoolFoo]
pool_size = 4

[PoolBar]
pool_size = 4

[CommandListReadValue]
local $id = 2
local $value = $PoolFoo[$PoolBar[$id]]
```

The last line uses three levels: the outer expression, `$PoolFoo[...]` and `$PoolBar[...]`.

## Expression Errors

A line that goes past either limit is rejected with one of these messages:

- `Expression has too many tokens`
- `Expressions are nested too deeply`

## Pool Size

`pool_size` can be at most **65536**. A larger value logs `pool_size <value> is above the maximum 65536, using the maximum.` and the pool uses 65536. See [Pool Size](../pools/declaration.md#pool-size).

## IniParam Rows

IniParams can have at most **16384** rows. The highest row number of an IniParam in use sets the size of the IniParams texture. More than **256** rows log `NOTICE: <count> requested IniParams exceeds the recommended 256`, and the rows still work.

## Path Length

A path can have at most **259** characters. A longer path is not used, and the log shows `Path for <what> is too long (<length> characters, the limit is <limit>): <path>`.

For `filename` of `[Resource]` and `[Sound]` and for custom shader files, a path next to the INI file that is too long logs `Path is too long (<length> characters, the limit is 259), trying the DLL folder instead: <path>`.

The frame analysis directory is limited to **227** characters. The directory settings are limited to **211** characters, to leave room for the file names created inside them.

## INI Value Length

Some settings are read into a fixed buffer of 260 characters. A longer value is cut to 259 characters, and the warning `"key=value" too long` is logged with the section name. The warning shows the whole line, so a long value is repeated in the log. Keep long paths and lists short.

The settings with this limit include:

- `[Resource]`: `filename`, `format`, `bind_flags`, `misc_flags`.
- `[Sound]`: `filename`.
- `[TextureOverride]` and `[Filter]`: `Iteration` and the `match_` keys, except `match_priority` and `match_confidence`.
- `[ShaderOverride]`: `model`.
- `[CustomShader]`: shader paths, `flags`, `blend`, `alpha`, `stencil_front`, `stencil_back`, `topology`, `sampler`.
- `[Rendering]`: `cache_resource_data` and the text values of the `fix_` keys.
- `[Hunting]`: `marking_actions` and `analyse_options`.
- Key bindings in `[Hunting]`, `[Device]` and `[Input]`.
- Any setting that takes one name from a fixed list, except `transition_type` and `release_transition_type`, which have no limit.

Command lines and `data` have no such limit.
