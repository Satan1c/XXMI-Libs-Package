# PCRE2 JIT for ShaderRegex

`[ShaderRegex]` patterns are compiled with PCRE2 JIT, which turns a pattern into machine code.
Matching then runs that code instead of the PCRE2 interpreter.

There is no key for JIT.
A pattern that JIT cannot compile is matched by the interpreter.
A shader found in the [shader regex cache](shader-regex-cache.md) is not matched at all.

## JIT stack

Each thread that matches gets its own JIT stack.
It starts at 32 KiB and can grow to 1 MiB; no key changes these sizes.

When a match runs out of stack, it runs again in the interpreter.
If the stack cannot be allocated, the thread uses the PCRE2 default stack of 32 KiB.

## Log messages

| Message | Meaning |
|---------|---------|
| `PCRE2 JIT compiled (<N> bytes), matches will use JIT code` | The pattern uses JIT. Level `info`. |
| `PCRE2 JIT not used for this pattern, falling back to interpreter` | The pattern uses the interpreter. Level `info`. |
| `final PCRE2 options for [<section>]: 0x<hex>` | The compile options of a pattern section, logged each time it is parsed. Level `info`. |
| `WARNING: could not allocate a PCRE2 JIT stack, using the default 32K one` | Logged once, as a warning. |

A pattern that did not change since the last load is not compiled again, so it logs no JIT line on reload.
