# Live reload

Live reload applies changes to the config and to the shader fixes while the game runs.
The keys are in the `[Hunting]` section. See [Hunting settings](settings/hunting.md).

| Key | Sample binding | Action |
|-----|----------------|--------|
| `reload_fixes` | `no_modifiers VK_F10` | Reloads the shader fixes in `ShaderFixes`. |
| `reload_config` | `no_modifiers VK_F10` | Reloads `d3dx.ini` and the files it includes. |
| `wipe_user_config` | `ctrl alt no_shift VK_F10` | Deletes `d3dx_user.ini`, then reloads the config. |

The sample uses F10 for both reload keys, as its comments allow.
`reload_config` and `wipe_user_config` work with hunting off. `reload_fixes` needs `hunting` set to `1` or `2`.
The DLL also reloads the config once by itself, on the first `Present` after `[System] config_initialization_delay` seconds. A negative value turns this reload off. A reload does not read `[Input] input` again, so the state set with `toggle_input` stays.

## Reload config

Pressing `reload_config` reloads the config in the `Present` call that reads the key. It does these steps in order:

1. Clears the overlay notices and all key bindings. Running transitions stop, and `hold` and `toggle` overrides are reset.
2. If `wipe_user_config` was pressed, deletes `d3dx_user.ini`.
3. Saves changed persistent variables to `d3dx_user.ini`. After a wipe there is nothing to save.
4. Reads `d3dx.ini` and its includes again. Keys are registered again from the new file.
5. Marks the reloaded shaders so they are patched again with the new settings. A shader that no `[ShaderRegex]` section matches any more goes back to its original.
6. Runs `[Constants]` again.
7. Checks the user config for [unknown settings](persistent-variables.md#unknown-settings).

When the reload finishes, the overlay shows `Reloaded config in <seconds>s`.
Some settings take effect only after a restart. The comments in the sample `d3dx.ini` mention this for the reload key.

## Reload fixes

Pressing `reload_fixes` does these steps:

1. Looks in `ShaderFixes` for the files of each shader. It tries `<hash>-<type>_replace.bin`, `<hash>-<type>_replace.txt`, `<hash>-<type>.bin` and `<hash>-<type>.txt` in this order, as [shader creation](../graphics/dx11/shader-fixes.md#load-order) does. A file with extra text in the name, such as `0123456789abcdef-vs_bad.txt`, is not loaded. A file is skipped when neither it nor a file it includes changed since the last load.
2. Replaces the shader with the first file that loads. When a `_replace.txt` file does not compile, the assembly file is used. Without one, the replacement in use stays. It also stays when Direct3D cannot create the compiled shader; the assembly file is not tried then. A shader that the game has not created yet gets its file when it is created.
3. Reverts every replaced shader without a file in `ShaderFixes` to its original code. The log shows `Reverting <hash> not found in ShaderFixes`. This also removes `[ShaderRegex]` patches. They come back at the next config reload, or when the game creates the shader again. The sample binds both reload keys to F10, so one press does both.

When the reload finishes, the overlay shows `successfully reloaded shaders from ShaderFixes` or `FAILED to reload shaders from ShaderFixes`. One file that does not compile or assemble is enough for `FAILED`, even when the assembly file is used instead.

## Example: test a fix without restarting

1. Set `hunting = 1` in `d3dx.ini` if it is `0`. Press `reload_config` to apply it without a restart.
2. Edit `ShaderFixes/0123456789abcdef-ps_replace.txt` (the hash is a placeholder).
3. Press `reload_fixes` (`F10`) and check the game.
4. Delete the file, and its `.bin` file if there is one, and press `reload_fixes` again to revert the shader.
