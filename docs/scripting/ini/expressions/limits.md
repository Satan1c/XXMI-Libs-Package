# Limits

Expressions, pools, paths and INI values have fixed limits. Going past one logs a warning.

## Expression Tokens

An expression can have at most **512** tokens. Operators, parentheses and operands each count as one. Index expressions, such as the one in `$PoolFoo[...]`, count towards the same total as the outer expression.

## Expression Nesting

Expressions can nest at most **16** levels deep. The outer expression is one level, and each index expression inside it adds one, as in `$PoolFoo[$PoolBar[$id]]`. Parentheses do not add a level.

## Expression Errors

A line that goes past either limit is rejected. The log shows the text being parsed with a caret under the error position:

```text
Syntax Error: <expression>
              ^: Expression has too many tokens
```

For `Expression has too many tokens`, the caret is under the token that passed the limit. For `Expressions are nested too deeply`, the message shows the innermost index expression with the caret at its start. More `Syntax Error` messages for the enclosing expressions follow.

## Pool Size

`pool_size` can be at most **65536**. A larger value logs `pool_size <value> is above the maximum 65536, using the maximum.` with the section name, and the pool has 65536 elements. See [Pool Size](../pools/declaration.md#pool-size).

## Path Length

Windows paths are limited to 259 characters here. A longer path is not used, and the log shows `Path for <what> is too long (<length> characters, the limit is <limit>): <path>`. The frame analysis directory is limited to 227 characters and `override_directory` and `cache_directory` to 211, to leave room for the file names created inside them.

## INI Value Length

Some settings are read into a fixed buffer of 260 characters. A value longer than 259 characters is cut to that length, and the warning `"key=value" too long` is logged with the section name. The warning shows the whole line, so a long value is repeated in the log.

Settings that use this buffer include the `filename`, `format`, `bind_flags`, `misc_flags` and `model` keys, and the `match_` keys other than `match_priority`, `match_confidence` and a single `match_dhash`. Keep long paths and lists short.
