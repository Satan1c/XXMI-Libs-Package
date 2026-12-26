# Limit Errors and Warnings

## Limit Errors

| Message | Cause | Fix |
| ------- | ----- | --- |
| `Expression has too many tokens` | An expression has more than 512 tokens. | Split it into several variables. |
| `Expressions are nested too deeply` | Expressions nest more than 16 levels. | Store inner indices in variables first. |
| `pool_size <value> is above the maximum 65536, using the maximum.` | `pool_size` is too large. | Use 65536 or less. |
| `Path for <what> is too long (...)` | A file or directory path is over the limit. | Shorten the folder or file names. |
| `Path is too long (<length> characters, the limit is 259), trying the DLL folder instead: <path>` | The path of a file beside the INI file is over the limit. | Shorten the folder or file names. |
| `Path for the deduped frame analysis directory is too long: <dir>` | The directory path is over the limit. | Move the game folder to a shorter path. |
| `Command list recursion limit exceeded! Circular reference?` | Command lists run each other more than 256 levels deep. | Remove the `Run` that leads back to the same list. |
| `Resource targets are nested too deeply (at most 4 levels)` | A resource target has another target in its index, more than 4 levels deep. | Store the inner index in a variable first. |
| `The Match expression is too long` | A Match expression has more than 256 parts. | Shorten it. |
| `The Match expression is nested too deeply` | A Match expression nests more than 32 levels. | Use fewer nested brackets. |
| `"<key>=<value>" too long` | The value does not fit the setting. | Shorten it. |
| `Slot index <n> out of range for <stage>s slot type (max <n>)` | The slot does not exist. | Use a slot up to the number shown. |
| `Range [<a>:<b>] is invalid (limit <n>)` | A range is reversed or goes past the limit. | Correct the range. |
| `Slot range and pool range sizes differ (<n> vs <n>)` | The two ranges of a copy have different lengths. | Use ranges of the same length. |
| `dump needs a pool element or a pool range: <target>` | `Dump` names a whole pool. | Add an index or a range. |
| `checktextureoverride needs a pool element or a pool range: <value>` | `CheckTextureOverride` names a whole pool. | Add an index or a range. |

See [Limits](../../scripting/ini/expressions/limits.md) for the exact values.

## Configuration Warnings

| Message | Cause and fix |
| ------- | ------------- |
| `Unterminated bracket expression` | A `[` has no matching `]`. Close it. |
| `Empty section name: "<line>"` | A section header has no name. Name the section or remove the line. |
| `Duplicate section found` | Two sections have the same name in one namespace, and the first one is kept. Rename one. |
| `Unknown section type` | The section name starts with no known type. Check the spelling. |
| `Entry outside of section: <line>` | The line comes before the first section. Only `namespace` and `condition` work there. |
| `Malformed line: "<line>"`, `No value found for: "<line>"` | The line has no `=`, or nothing after it. |
| `Duplicate key found: <key>`, `Duplicate non-command list key found: <key>` | The key is set twice in one section. Remove one. |
| `Unrecognised entry: <line>` | The section does not have this key, or the command could not be read. Check the spelling. |
| `Scope unbalanced` | An `if` has no `endif`, or the reverse. |
| `File included multiple times: <path>` | Two include lines name the same path. Remove one. See [Configuration](../configuration.md#include-keys). |
| `Illegal Global Variable Name: "<name>"`, `Redeclaration of <name>` | The variable name is not allowed, or the variable is declared twice. |
| `Unable to parse include condition: <condition>` | The `condition` of a file is not a valid expression, so the rest of the file is not read. |
| `Include condition could not be statically evaluated: <condition>` | The `condition` of a file uses a value that is known only at run time, so the rest of the file is not read. |
| `Unrecognised Enum: <key>=<value>`, `Unknown Enum: <key>=<value>`, `Unknown option: <word>` | The value is not in the list of accepted words. |
| `Missing Key=` | A `[Key*]` section has no `Key` line. Add one. |
| `Back= only works with type = cycle` | Remove the `Back` line, or set `type = cycle`. |
| `release_transition only works with type = hold or toggle` | The key ignores it. Remove the line, or change the type. |
| `Invalid condition = "...", so it never runs` | The `condition` of a key or preset is not a valid expression. Correct it. |
| `Pool variables are not supported here: $...` | A key or preset sets a pool variable. Set it in a command list, and use `Run`. |
| `NOTICE: [Rendering] <key> is no longer supported, ignoring it` | The key was removed. Delete the line. |
| `Option ini_params=<n> out of range` | The slot does not exist, so the IniParams texture is not bound. Use a slot from 0 to 127. |
| `NOTICE: <n> requested IniParams exceeds the recommended 256` | A mod uses an IniParams number above the recommended count. Use lower numbers or named variables. |
| `Invalid flag <flag>`, `Duplicate flag <flag>` | A flag name in `match_bind_flags`, `match_cpu_access_flags` or `match_misc_flags` is unknown or repeated. |
| `[Rendering] <key> is empty, ignoring it` | `override_directory` or `cache_directory` has no value, so the folder is not set and shader fixes are not loaded. Set a path. |
| `Unrecognised <key>=<value>, expected a texture name and a register` | A depth texture setting is missing one of the two. Give both. |
| `override_byte_stride * override_vertex_count does not fit in 32 bits, skipping the resize.` | The two values are too large together, so the buffer keeps its size. The rest of the section still works. Correct them. |
| `Cannot add bind flag 'constant_buffer' to resource '<name>' because it has incompatible bind flags` | A constant buffer cannot have other bind flags. Use a separate resource for them. |
| `Value too wide for the <n>-bit channel: 0x...` | A hex value in `data` has more bits than its channel, so it is cut. Use fewer digits or a wider format. |
| `Unrecognised fix_ZRepair_DepthTextureHash=<value>, expected a texture hash` | The value has more than 8 hex digits or is not hexadecimal. Copy the texture hash again. |
| `No input layout so far has an element <NAME><index> in vb<slot> to override` | `ElementFormat` or `ElementOffset` ran for 300 frames and no input layout had that element in that slot. Check the semantic name, its index and the slot. |
| `<key> has no effect when blending is disabled` | A `[CustomShader*]` section sets `alpha` for a target with `blend = disable`. Remove the `alpha` line, or give `blend` an operation. |
| `Custom shader has no commands such as Draw or Dispatch, so running it does nothing` | Add a draw or dispatch command, such as `Draw = from_caller`. |
| `Failed to create the <state> state (hr=0x...), so the section does not set it` | Direct3D rejected the blend, depth stencil, rasterizer or sampler state of a `[CustomShader*]` section, so the game's state stays bound. Correct the state keys. Shown once per section. |
| `[X] only picks a slot to assign to: read the matching slot with src-, as in src-ps-t[X]` | A slot filter was read, as in `ResourceA = ps-t[FilterFoo]`. Write `src-ps-t[FilterFoo]`. |
| `"this" is the target of a clear call here, which is read-only, so the assignment does nothing` | A section that runs on a clear assigns to `this`. Assign to a slot or resource by name. Shown once per line. |
| `The arguments of an indirect draw must be in a buffer, so the draw is skipped` | `DrawInstancedIndirect`, `DrawIndexedInstancedIndirect` or `DispatchIndirect` got a texture. Use a buffer. Shown once per line. |
| `The region to copy has no data in the source buffer, so nothing is copied` | The offset of a `->Region` copy is past the end of the source, or less than one element is left. Correct the offset or size. Shown once per line. |
| `Nothing is cleared: the target has no render target, depth stencil or unordered access view` | `Clear` got a resource that cannot be cleared. Shown once per line. |
| `<sound>->Speed must be between 0.5 and 2` | A constant in a sound assignment is out of range, so it is clamped. `Volume` has a warning of the same form. |
| `Ignored in an included file, it only works in d3dx.ini: <line>` | The key is read before the included files. Move it to `d3dx.ini`. |

## File and Shader Warnings

| Message | Cause and fix |
| ------- | ------------- |
| `Cannot open log file, logging disabled` | The log file cannot be created, and nothing is logged to it. The message has the file name and `errno`. Check the folder permissions. |
| `Shader not found: <path>` | The file of a shader key in `[CustomShader*]` does not exist. Check the path. |
| `Error compiling custom shader <path>` | The HLSL of a `[CustomShader*]` section did not compile. Correct the error shown with it. |
| `Error assembling <file>: <error>` | An assembly file in ShaderFixes has an error. Correct what the error names. |
| `Shader file name does not start with a hash: <file>` | Shown by `reload_fixes`. Start the name with the 16 hex digits of the shader hash. |
| `Sound: cannot stream <path> for [<section>]: <reason>` | The file is not a WAV or MP3 that can be streamed. The reason says what to convert it to. |
| `WARNING: Shader slot out of range (valid slots are 0-<last>), reading as not declared` | A shader declaration query names a slot that does not exist, and it reads as `-1`. This warning is logged once. |
| `Error reading custom buffer from file <file>` | The file is over 4 GiB, does not fit in the free memory, or the read failed. Use a smaller file, or check that the file can be read. |
| `A Region or buffer offset reaches past the cached data of its source, so the hash region is cut to what is cached` | A hashed region is larger than the data available. Reduce the offset or size. This warning is logged once. |
