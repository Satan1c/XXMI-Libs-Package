# Logging

XXMI writes its log to `d3d11_log.txt` in the directory that holds the DLL.
The file opens on the first device or factory call, and only when `log_level` names a level other than `disabled`, or when `log_level` is absent or not recognised and `calls = 1` is set.
If the file cannot be opened, logging is disabled, and the overlay shows the path and `errno`.
Each run overwrites the file.

The first lines are a banner:

- `D3D11 DLL starting init` with the DLL version and the start time, in the C `asctime` format.
- `Game path` and `3DMigoto path`.
- The `d3dx.ini` settings, starting with `[Logging]`.

## Levels

| Name | Value |
|------|-------|
| `disabled` | 0 |
| `warning` | 1 |
| `info` | 2 |
| `debug` | 3 |

## Settings

Set these keys in the `[Logging]` section of `d3dx.ini`. See [Logging settings](settings/logging.md) for the effect of each key:

| Key | Default | Meaning |
|-----|---------|---------|
| `log_level` | `disabled` | Level to write, from the table above |
| `show_warnings` | `true` | Show warnings on the overlay and play the warning beep. With `0`, errors and notices still show |
| `unbuffered` | `false` | Write without buffering |
| `debug_locks` | `false` | Enable lock dependency checks |
| `force_cpu_affinity` | `false` | Set the process CPU affinity |
| `crash` | `0` | Install a crash handler |

The defaults are the values used when a key is absent.
A `log_level` in an included file replaces the one in `d3dx.ini` once the included files are read.
The sample `d3dx.ini` sets `log_level` to `disabled` and `show_warnings` to `0`.
[Deprecated and removed features](../scripting/ini/deprecated.md) lists old and removed `[Logging]` keys.

To write the info level without buffering:

```ini
[Logging]
log_level = info
unbuffered = 1
```

- `calls` and `debug` are the older keys, read only when `log_level` is absent or not recognised. `calls = 1` then opens the log at the `info` level. With `debug = 1` as well, the level is `debug`.
- The DLL flushes the log on every `Present` call.

## Raise the detail

- Set `log_level = info` to see the messages in the table below. The `dump_on_<type>` and `Max hard links exceeded` messages are in the `log.txt` of the frame analysis folder, and `d3d11_log.txt` has them only at `debug`.
- Set `log_level = debug` to see the most lines. It includes the `info` messages.
- Each frame analysis folder has its own `log.txt` with the analysis messages.

## Common messages

These messages come from hunting, frame analysis, reload and user settings.
Messages about limits, names and config syntax are in [Limit errors and warnings](troubleshooting/limit-errors-and-warnings.md) and [Error codes](troubleshooting/error-messages.md).

| Message | Cause | Fix |
|---------|-------|-----|
| `Frame Analysis Context is missing: Restart the game with hunting enabled` | The device context was created without frame analysis support. `hunting = 0` does not cause this, because it is read as soft disabled. | Restart the game. |
| `Frame analysis aborted` | The `analyse_frame` key was pressed during an analysis. | None. Press the key again to start a new analysis. |
| `Error creating frame analysis directory: <code>` | The analysis folder could not be created. The number is a Windows error code. | Check that the DLL folder is writable. A second analysis in the same second also fails, so press the key again. |
| `WARNING: dump_on_<type> used on deferred context, but no deferred_ctx options enabled` | `dump_on_unmap` or `dump_on_update` runs on a deferred context with no deferred option set. | Add `deferred_ctx_immediate` or `deferred_ctx_accurate` to `analyse_options`. |
| `Symlinking <new> -> <old> failed (0x<code>), trying hard link` | Windows did not create the symbolic link requested by `symlink`. | None needed. The file is saved as a hard link. |
| `Max hard links exceeded, rotating deduped file: <name>` | A deduplicated file reached the hard link limit. | None. A new copy is started. |
| `marked shader file already exists: <path>` | Marking found a file with the same name in `ShaderFixes`. | None. The old file is kept. Rename or delete it to write it again. |
| `cached shader found, but lacks a matching .txt file: <path>` | A `.bin` shader cache file has no source text file in `ShaderFixes`. | Add the matching `.txt` file or delete the `.bin` file. |
| `FAILED to copy Marked shader to ShaderFixes` | Marking wrote no file. The shader is not selected, the HLSL did not decompile, or `ShaderFixes` is not writable. | Add `asm` to `marking_actions` when `hlsl` or `regex` is set, or check that `ShaderFixes` is writable. |
| `override_directory is not set in [Rendering], so the marked shader is not saved` | A shader was marked with no folder for shader fixes. With `mono_snapshot`, a message of the same form names the screenshot. | Set `override_directory` in `[Rendering]`. |
| `FAILED to reload shaders from ShaderFixes` | `reload_fixes` found a file that did not compile or assemble. The message above it names the error. | Correct the file and press `reload_fixes` again. |
| `Reverting <hash> not found in ShaderFixes` | ShaderFixes has no file for this shader any more, `.bin` files included, so the original code runs again. | None needed. Restore the file and press `reload_fixes` to use it again. |
| `Cleared <n> unknown user settings from d3dx_user.ini` | The settings are not declared by any loaded mod, and `clear_unknown_settings` is on. | Declare the variables with `persist`, or set `clear_unknown_settings = 0` in `[System]` to keep them. |
| `Unable to save settings in <file>` | The user config file cannot be written. | Check the write permission of the file and its folder. |
| `Recursive include path "<path>" not found` | An `include_recursive` folder does not exist. The path in the message ends in `\*`. | Correct the path in `[Include]`. |
| `NOTICE: Detected <n> unknown user settings in d3dx_user.ini` | The user config has settings that no loaded mod declares. | See [Unknown settings](persistent-variables.md#unknown-settings). |
| `WARNING: UNABLE TO PARSE KEY BINDING <key>=<value>` | The key name is not known, a key code has extra text, as in `0x41zz`, or the line ends with a comment. The binding is ignored. | See [Key syntax](key-bindings.md#key-syntax). |
| `HLSL decompilation failed. Falling back to assembly` | The marked shader could not be decompiled or its HLSL did not compile. | None needed. The disassembly is written. |
| `error copying <type> hash <hash> to clipboard` | The clipboard could not be written. | Mark the shader again. |
| `Frame analysis hold mode ended after <n> complete frames` | The key of a `hold` analysis was released. | None. |
