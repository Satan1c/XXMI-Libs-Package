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

## Reload config

Pressing `reload_config` queues a reload. The reload runs at the next `Present` call. It does these steps in order:

1. Clears the overlay notices and all key bindings.
2. If `wipe_user_config` was pressed, deletes `d3dx_user.ini`.
3. Saves changed persistent variables to `d3dx_user.ini`.
4. Reads `d3dx.ini` and its includes again. Keys are registered again from the new file.
5. Marks the reloaded shaders so they are patched again with the new settings.
6. Runs `[Constants]` again.

When the reload finishes, the overlay shows `Reloaded config in <seconds>s`.
Some settings take effect only after a restart. The comments in the sample `d3dx.ini` mention this for the reload key.

## Reload fixes

Pressing `reload_fixes` does these steps:

1. Reads every `.txt` file in `ShaderFixes` whose name is 16 characters, a dash, then two or more characters. Examples are `0123456789abcdef-ps_replace.txt` and `0123456789abcdef-vs.txt`.
2. Replaces the shader with that hash, using the code in the file.
3. Reverts a shader whose file is gone to its original code. The log shows `Reverting <hash> not found in ShaderFixes`.

## Example: test a fix without restarting

1. Set `hunting = 1` in `d3dx.ini` if it is `0`. Press `reload_config` to apply it without a restart.
2. Edit `ShaderFixes/0123456789abcdef-ps_replace.txt` (the hash is a placeholder).
3. Press `reload_fixes` (`F10`) and check the game.
4. Delete the file and press `reload_fixes` again to revert the shader.
