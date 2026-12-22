# Configuration

XXMI reads its settings from `d3dx.ini` in the directory that holds the DLL.
Other settings files are added with `[Include]`.

## Include keys

The `[Include]` section accepts these keys:

| Key | Meaning |
|-----|---------|
| `include` | Load one INI file. The path is relative to the DLL directory. |
| `include_recursive` | Load every `.ini` file in a directory and its subdirectories. |
| `exclude_recursive` | Skip files and directories whose name matches a glob. |
| `user_config` | Settings file that stores persistent variables. Default `d3dx_user.ini`. |

`d3dx.ini` ships with `include_recursive = Mods`, which loads every INI file under `Mods`.

```ini
[Include]
include_recursive = Mods
exclude_recursive = DISABLED*
exclude_recursive = desktop.ini
```

- Exclude globs are matched case-insensitively against each file and directory name.
- A bad glob is logged at the info level and dropped.
- Only files with the `.ini` suffix are loaded. The suffix match is case-sensitive.
- Within a directory, INI files load before subdirectories. Names are sorted case-insensitively.
- An `include` line for a file that is already included gives a `File included multiple times` warning and is skipped. Files found by `include_recursive` are not checked against this.
- An unknown key in `[Include]` gives a warning and is ignored.
- Included files may contain their own `[Include]` section.

## Namespaces

Sections in included files use the namespaced name `<prefix>\<namespace>\<name>`, where `<prefix>` is the section type, such as `Key`.

- A `namespace = <name>` line before the first section of a file renames that file's namespace.
- A lookup from a file tries the namespaced name of the section first, then the plain name.
- The `include` paths in a namespaced `[Include]` section are prefixed with that namespace path.

## Reload

The reload key is `reload_config`, bound to `no_modifiers VK_F10` in the `[Hunting]` section by default.
Pressing it runs a reload, which does the following in order:

1. Clears notices and key bindings.
2. Saves the persistent variables.
3. Reloads the config file.
4. Marks the shaders again.
5. Runs `[Constants]` again.

Persistent variable values are kept across a reload. Only `wipe_user_config` clears them (see [persistent-variables.md](persistent-variables.md)).

## Notes

- `[System] skip_early_includes_load` defaults to `true`. With the default, includes are read on the first `Present` call, not at attach.
