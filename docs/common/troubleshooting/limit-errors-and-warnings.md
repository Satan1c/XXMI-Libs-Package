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
| `Pool range sizes differ (<n> vs <n>)` | The two ranges of a copy have different lengths. Nothing is written, and the warning is logged on every run. | Use ranges of the same length. |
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
| `A pool variable range is only allowed as ...` | A pool variable range is in a place that takes none, such as a resource copy or a value inside an expression. The line is not loaded: use one element, or one of the forms the message lists. |
| `Option ini_params=<n> out of range` | The slot does not exist, so the IniParams texture is not bound. Use a slot from 0 to 127. |
| `NOTICE: <n> requested IniParams exceeds the recommended 256` | A mod uses an IniParams number above the recommended count. Use lower numbers or named variables. |
| `Invalid flag <flag>`, `Duplicate flag <flag>` | A flag name in `match_bind_flags`, `match_cpu_access_flags` or `match_misc_flags` is unknown or repeated. |
| `[Rendering] <key> is empty, ignoring it` | `override_directory` or `cache_directory` has no value, so the folder is not set and shader fixes are not loaded. Set a path. |
| `Unrecognised <key>=<value>, expected a texture name and a register` | A depth texture setting is missing one of the two. Give both. |
| `override_byte_stride * override_vertex_count does not fit in 32 bits, skipping the resize.` | The two values are too large together, so the buffer keeps its size. The rest of the section still works. Correct them. |
| `Cannot add bind flag 'constant_buffer' to resource '<name>' because it has incompatible bind flags`, `Cannot add bind flags '<flags>' to resource '<name>' because it has incompatible bind flag 'constant_buffer'` | A constant buffer cannot have other bind flags. Use a separate resource for them. |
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
| `Sound: cannot stream <path> for [<section>]: <reason>` | The file cannot be streamed. The reason names the problem, and for another format or codec what to convert it to. |
| `WARNING: Shader slot out of range (valid slots are 0-<last>), reading as not declared` | A shader declaration query names a slot that does not exist, and it reads as `-1`. This warning is logged once. |
| `Error reading custom buffer from file <file>` | The file is over 4 GiB, does not fit in the free memory, or the read failed. Use a smaller file, or check that the file can be read. |
| `A Region or buffer offset reaches past the cached data of its source, so the hash region is cut to what is cached` | A hashed region is larger than the data available. Reduce the offset or size. This warning is logged once. |

## Other Warnings

| Message | Meaning | What to do |
| ------- | ------- | ---------- |
| `Unable to parse <type> value for "<key>" from empty string`, `Unable to parse <type> expression for "<key>": "<value>"` | The value is empty or not a number, so the key uses its default. | Correct the value or delete the line. |
| `Syntax Error: <text>` | An expression cannot be read at the place shown. | Correct the expression. |
| `Hex string parse error: <key>=<value>` | The value is not a hexadecimal number. | Correct the value. |
| `Ignored outside of the [Include] section in d3dx.ini: <key>=<value>` | The key works only in `[Include]` of `d3dx.ini`. | Move the line there. |
| `Statement "endif" missing "if"`, `Statement "if" missing "endif"` | The `if` and `endif` lines do not pair up. | Add the missing line. |
| `Illegal local variable name:  "<name>"` | The name of a `local` variable is not allowed. | Use another name. |
| `<sound>->Speed is set to something that is not a number, so it keeps its value` | A constant in a sound assignment is not a number. `Volume` has a warning of the same form. | Assign a number. |
| `String-to-typed-array parse error: <value>`, `Special value unsupported as normalized integer: <value>`, `Value out of [-1, +1] range: <value>`, `Value out of [0, +1] range: <value>` | A value in `data` does not fit the `format`. | Correct the value or use another format. |
| `Unsupported format for specifying initial data as text`, `Unsupported format <format> for specifying initial data` | `data` does not work with this `format`. Quoted text needs `R8_UINT`, `R8_SINT` or no format. | Use another format. |
| `Initial data currently only supported on buffers`, `Initial data and filename cannot be used together` | `data` works only in a buffer section without `filename`. | Use a buffer type, or keep only one of the two keys. |
| `Unrecognised blend operation <word>`, `Unrecognised blend source factor <word>`, `Unrecognised stencil function <word>` and similar | A state key of a `[CustomShader*]` section has an unknown word. | Check the spelling. |
| `Invalid uav_counter: <n> (use 0 or more, or -1 to leave the count alone)` | The number is below `-1`. | Correct the number. |
| `RegEx section missing shader_model`, `Missing corresponding pattern section` | A `[ShaderRegex*]` section has no `shader_model`, or a replacement has no pattern section. | Add the missing key or section. |
| `Named capture group overlaps with temp regs!` | A capture group has the name of a temp register. | Rename the group. |
| `<type> <hash> has no original shader to go back to, keeping its ShaderRegex patch` | After a config reload, the patch from before stays. Log only. | Restart the game to drop the patch. |
| `<type> <hash> shader model detection from bytecode failed; skipping ShaderRegex processing` | No `[ShaderRegex*]` section applies to this shader. Log only. | None needed. |
| `[<section>] has no filename` | A `[Sound*]` section names no file. | Add `filename`. |
| `Specified spatial radius "<n>" is below minimum "1".` | `pool_spatial_radius` is too small, so `1` is used. | Use 1 or more. |
| `hash=<hash> has more than 8 digits, only <hash> is used` | A texture hash has 8 hex digits. | Copy the hash again. |
| `Denominator is zero: <text>` | A match option divides by zero. | Correct the divisor. |
| `format, width, height, width_multiply and height_multiply do nothing in a section with draw call match options` | These keys apply when the game creates the resource, and there is no draw call then. | Move them to a section without draw call options. |
| `To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'` | The resource cannot be bound to this slot by reference. | Add `copy`. |
| `` Cannot reference `<name>` as a shader resource; use the `copy` option instead `` | The resource assigned to a slot filter cannot be bound as a shader resource. | Add `copy`. |
| `Slot range destination needs a pool, custom resource or null source`, `Slot range source needs a pool destination`, `A pool range pairs only with a slot range or another pool range` | The other side of the range has the wrong kind. | Use a pair that [slot ranges](../../scripting/ini/resources/slot-indexing.md#slot-ranges) allow. |
| `A pool opposite a slot range needs explicit bounds` | The pool has no `[first:last]`. | Add the bounds. |
| `Slot range source has incompatible bind flags`, `Pool range source has incompatible bind flags` | The source cannot be bound the way the destination needs. | Add `copy`, or change the bind flags of the source. |
| `Work in progress - slot filtering is only supported for ps-t slots` | A slot filter is used on another slot type. | Use `ps-t`, or name the slot. |
| `Cannot clear <name>: it is read-only` | `Clear` names a `src-` binding. | Clear the slot without `src-`, or a resource. |
| `Cannot copy a resource into filter pool <name>: ...`, `A filter pool cannot be copied to or from another pool: ...` | A filter pool takes one entry at a time. | Store each entry with `Pool[Filter.Name]`. |
| `` Cannot copy `<pool>` to `<pool>` (deep `copy` is not supported) `` | A pool can only refer to another pool. | Remove `copy`, or copy a range of elements. |
| `<command> needs one variable or a range of them: <value>` | `Store` or `store_async` names a whole pool. | Add an index or a range. |
| `Filter pool <name> has no value of its own: ...`, `A slot or resource cannot take filter pool <name> or its variables: ...`, `Cannot assign to filter pool <name> as a whole: ...` | A filter pool is used without an entry. | Use the form that the message shows. |
| `<name> is not a game binding: src- needs a t, cb, vb or ib slot, as in src-ps-t0` | `src-` is followed by another slot type. | Use one of the listed slots. |
| `<name> is read-only: assign to <slot>` | A line assigns to a `src-` binding. | Assign to the slot without `src-`. |
| `Store cannot read from the GPU on a deferred context, so it stores 0` | The buffer has no copy in the [resource data cache](../../graphics/dx11/resource-data-cache.md#store). | Cache its type with `cache_resource_data`. |
| `<line>: a deferred context cannot read from the GPU, so nothing is read there` | `store_async` ran on a deferred context. Log only. | Run it on the immediate context, for example from `[Present]`. |
| `<line>: reading back failed (hr=0x...), so the targets keep their values` | Direct3D did not return the data for `store_async`. Log only. | Look up the `hr` code. |
| `Inter-device transfer of [<name>] failed: <reason>`, `Inter-device transfer of [<name>] with depth/stencil format <format> may or may not work. ...` | The resource belongs to another Direct3D device and has to be copied over. | Fill the resource on the device that uses it. |
| `IniParam target <name> is out of range or reversed (<n> indices available)` | The index does not exist, or a range ends before it starts. | Correct the index or range. |
| `Sound: cannot load <path>: <reason>` | The file is missing or cannot be decoded, so the sound does not play. | Correct what the reason names. |
| `repeat_rate: <n> is outside 0-1000, using <n>`, `async_frame_budget: <n> is negative, using 0 (unlimited)` | The number is out of range. | Correct the number. |
| `Unrecognised persistent variable: <name> = <value>` | The user config has a setting that no loaded mod declares. Log only. | See [Unknown settings](../persistent-variables.md#unknown-settings). |
| `> Wiped user config file d3dx_user.ini` | The `wipe_user_config` key deleted the saved settings. | None needed. |
| `Exception while patching shader` | A `[ShaderRegex*]` section failed on a shader that was marked for a dump, so the dump has no patch. | Check the patterns of the sections. |
| `<thread>: Potential deadlock scenario detected: Lock <name> taken after <name>` | Two locks of the DLL are taken in both orders. Shown only with `debug_locks = 1`. | Report it with the log. |
| `Failed to hook SetWindowPos for full_screen=2` | The DLL cannot block the game's `SetWindowPos` calls, as `full_screen = 2` asks. | Use another `full_screen` value. |
| `force_full_screen_on_key: Unable to find swap chain` | The key was pressed before the game created its swap chain. | Press it again later. |
