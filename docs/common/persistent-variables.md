# Persistent variables

A persistent variable keeps its value across game restarts.
XXMI stores it in the user config file, `d3dx_user.ini` by default.

## Declaring

Declare the variable in `[Constants]` with the `persist` keyword:

```ini
[Constants]
global persist $my_setting = 1
```

The key written to the user config file is the variable name, including the `$`. For a variable declared in an included file, the key also holds the namespace of that file, in lower case: `$my_setting` in `Mods\MyMod\mod.ini` is saved as `$\mods\mymod\mod.ini\my_setting`.

## Storage

The file name comes from `[Include] user_config`, which defaults to `d3dx_user.ini` in the DLL directory.
The file is read only when it exists.

XXMI writes this header to the file:

> 3DMigoto will overwrite this file whenever any persistent settings are altered by hot key or command list. Tag global variables with the "persist" keyword to save them in this file.

After the header, each save writes a `[Constants]` section with one line per persistent variable. Values have up to nine significant digits.
A save rewrites the whole file.

## When values are saved

- The DLL checks on `Present` whether `[System] settings_auto_save_interval` seconds have passed since the last save. The default is `60`. It writes the file only when a persistent variable has changed. A negative value turns automatic saving off.
- A reload (`reload_config`) saves changed values before it reloads the config.
- The DLL does not save on exit.
- `wipe_user_config` deletes the file.

## Unknown settings

The file can hold settings that no loaded mod declares. `[System] clear_unknown_settings` sets what happens to them. See [System settings](settings/system.md).

- `true` (default): the settings are removed after a grace reload.
- `false`: the settings are kept.

## Resetting

`wipe_user_config` (default `ctrl alt no_shift VK_F10`) deletes the user config file and reloads the config.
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
