# Limit Errors and Warnings

## Limit Errors

| Message | Cause | Fix |
| ------- | ----- | --- |
| `Expression has too many tokens` | An expression has more than 512 tokens. | Split it into several variables. |
| `Expressions are nested too deeply` | Expressions nest more than 16 levels. | Store inner indices in variables first. |
| `pool_size <value> is above the maximum 65536, using the maximum.` | `pool_size` is too large. | Use 65536 or less. |
| `Path for <what> is too long (...)` | A file or directory path is over the limit. | Shorten the folder or file names. |
| `Path for the deduped frame analysis directory is too long: <dir>` | The directory path is over the limit. | Move the game folder to a shorter path. |

See [Limits](../../scripting/ini/expressions/limits.md) for the exact values.

## Configuration Warnings

| Message | Cause and fix |
| ------- | ------------- |
| `Unterminated bracket expression` | A `[` has no matching `]`. Close it. |
| `Empty section name: "<line>"` | A section header has no name. Name the section or remove the line. |
| `[Rendering] <key> is empty, ignoring it` | `override_directory` or `cache_directory` has no value, so the default is used. Set a path or remove the key. |
| `Unrecognised <key>=<value>, expected a texture name and a register` | A depth texture setting is missing one of the two. Give both. |
| `override_byte_stride * override_vertex_count does not fit in 32 bits, skipping the override.` | The two values are too large together, so the override is not applied. Correct them. |
| `Cannot add bind flag 'constant_buffer' to resource '<name>' because it has incompatible bind flags` | A constant buffer cannot have other bind flags. Use a separate resource for them. |

## File and Shader Warnings

| Message | Cause and fix |
| ------- | ------------- |
| `Cannot open log file, logging disabled` | The log file cannot be created, and nothing is logged to it. The message has the file name and `errno`. Check the folder permissions. |
| `Shader file name does not start with a hash: <file>` | A shader file is named incorrectly. Start the name with the shader hash. |
| `WARNING: Shader slot out of range (valid slots are 0-<last>), reading as not declared` | A shader declaration query names a slot that does not exist, and it reads as `-1`. This warning is logged once. |
| `Error reading custom buffer from file <file>` | The file is over 4 GiB, does not fit in the free memory, or the read failed. Use a smaller file, or check that the file can be read. |
| `A Region or buffer offset reaches past the cached data of its source, so the hash region is cut to what is cached` | A hashed region is larger than the data available. Reduce the offset or size. This warning is logged once. |
