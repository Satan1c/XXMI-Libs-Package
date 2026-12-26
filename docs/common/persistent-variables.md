# Persistent variables

A persistent variable keeps its value across game restarts.
XXMI stores it in the user config file, `d3dx_user.ini` by default.

## Declaring

Declare the variable in `[Constants]` with the `persist` keyword:

```ini
[Constants]
global persist $my_setting = 1
```

A name starts with a letter or `_` and has letters, digits and `_`. Other names give an `Illegal Global Variable Name` warning, and a second declaration gives a `Redeclaration of` warning.

The key written to the user config file is the variable name, including the `$`. For a variable declared in an included file, the key also holds the namespace of that file, in lower case: `$my_setting` in `Mods\MyMod\mod.ini` is saved as `$\mods\mymod\mod.ini\my_setting`.
If the file has a `namespace = MyMod` line, the key is `$\mymod\my_setting`. Variable names are saved in lower case.

## Storage

The file name comes from `[Include] user_config`, which defaults to `d3dx_user.ini`, also when the value is empty. A relative path starts at the DLL directory.
The file is read after all other files, and only when it exists. The saved values are set at the end of `[Constants]`, so they replace plain assignments there. Use `post` for a command that must run after them.
Variables of a pool with `pool_persist_variables` are saved in the same file.

XXMI writes a comment header to the file. The [example](#example) shows its text.

After the header, each save writes a `[Constants]` section with one line per persistent variable. Values have up to nine significant digits.
A save rewrites the whole file.

## When values are saved

- Every `[System] settings_auto_save_interval` seconds (default `60`), the DLL checks on `Present` for changed persistent variables. It writes the file only when one has changed. A negative value turns automatic saving off.
- A reload (`reload_config`) saves changed values before it reloads the config.
- The DLL does not save on exit.
- `wipe_user_config` deletes the file.

## Unknown settings

The file can hold settings that no loaded mod declares. A saved pool element past the present `pool_size` counts as one of them. `[System] clear_unknown_settings` sets what happens to them. See [System settings](settings/system.md).

- `true` (default): the settings are removed when two reloads in a row find the same unknown settings. The overlay shows `NOTICE: Detected <n> unknown user settings` first.
- `false`: the settings are kept.

## Resetting

`wipe_user_config` deletes the user config file and reloads the config. It has no default key; the sample `d3dx.ini` binds it to `ctrl alt no_shift VK_F10`.
After that, each variable has the value in its `global persist` declaration.
See [Live reload](live-reload.md) for the other reload keys.

## Example

With these declarations in `Mods\MyMod\mod.ini`:

```ini
[Constants]
global persist $my_setting = 1
global persist $camera_zoom = 0.75
```

After the next save, `d3dx_user.ini` contains the current values:

```text
; AUTOMATICALLY GENERATED FILE - DO NOT EDIT
;
; 3DMigoto will overwrite this file whenever any persistent settings are
; altered by hot key or command list. Tag global variables with the "persist"
; keyword to save them in this file. Use the post keyword in the [Constants]
; command list if you need to do any intialisation after this file is loaded.
;
[Constants]
$\mods\mymod\mod.ini\my_setting = 1
$\mods\mymod\mod.ini\camera_zoom = 0.75
```

The header says not to edit the file. Edits are lost at the next save, so change the value in the game or with a command instead.
