# Persistent variables

A persistent variable keeps its value across game restarts.
XXMI stores it in the user config file, `d3dx_user.ini` by default.

## Declaring

Declare the variable in `[Constants]` with the `persist` keyword:

```ini
[Constants]
global persist $my_setting = 1
```

## Storage

The file name comes from `[Include] user_config`, which defaults to `d3dx_user.ini` in the DLL directory.
The file is read only when it exists.

XXMI writes this header to the file:

> 3DMigoto will overwrite this file whenever any persistent settings are altered by hot key or command list. Tag global variables with the "persist" keyword to save them in this file.

## When values are saved

- The DLL checks on `Present` every `[System] settings_auto_save_interval` seconds (default `60`). It writes the file only when a persistent variable has changed.
- A reload (`reload_config`) saves changed values before it reloads the config.
- The DLL does not save on exit.
- `wipe_user_config` deletes the file.

## Unknown settings

The file can hold settings that no loaded mod declares. `[System] clear_unknown_settings` sets what happens to them.

- `true` (default): the settings are removed after a grace reload.
- `false`: the settings are kept.

## Resetting

`wipe_user_config` (default `ctrl alt no_shift VK_F10`) deletes the user config file.
