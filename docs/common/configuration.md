# Configuration

XXMI reads its settings from `d3dx.ini` in the directory that holds the DLL.
Other settings files are added with `[Include]`.

## Include keys

The `[Include]` section accepts these keys:

| Key | Meaning |
|-----|---------|
| `include` | Load one INI file. The path is relative to the folder of the file that has the `[Include]` section. |
| `include_recursive` | Load every `.ini` file in a directory and its subdirectories. The path is relative in the same way. Their keys count as mod keys for [`input_disable_mode`](settings/input.md). A missing directory gives a warning on the overlay. |
| `exclude_recursive` | Skip files and directories whose name matches a glob. Read only from the `[Include]` section of `d3dx.ini`. |
| `user_config` | Settings file that stores persistent variables. Default `d3dx_user.ini`. Read only from the `[Include]` section of `d3dx.ini`. |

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
- An unknown key in `[Include]` gives a warning and is ignored.
- Any section whose name starts with `Include`, such as `[IncludeMods]`, works the same way.
- Each file is read once, also when both `include` and `include_recursive` find it. An include line that names the same path a second time gives a `File included multiple times` warning.
- Included files may contain their own `[Include]` section. Only `include` and `include_recursive` work there. `exclude_recursive` and `user_config` work only in the `[Include]` section of `d3dx.ini`; elsewhere they are ignored with a warning.
- A missing `include` file shows `Error opening <file>` on the overlay.
- The user config file is loaded after all included files.
- If the game directory also has a `d3dx.ini`, it is not used, and the overlay shows `Detected a conflicting d3dx.ini in the game directory that is not being used.`

## Namespaces

Sections in included files use the namespaced name `<prefix>\<namespace>\<name>`, where `<prefix>` is the section type, such as `Key`.

Without a `namespace` line, the namespace is the path of the file relative to the DLL directory. `[KeyFoo]` in `Mods\MyMod\mod.ini` becomes `Key\Mods\MyMod\mod.ini\Foo`. Sections such as `[Constants]` and `[Present]` are not renamed.

- A `namespace = <name>` line before the first section of a file renames that file's namespace.
- A lookup from a file tries the namespaced name of the section first, then the plain name.
- `include` paths stay relative to the folder of the file. A `namespace` line does not change that.

## Reload

See [Live reload](live-reload.md) for the reload keys and the order of steps.

## Notes

- `[System] skip_early_includes_load` defaults to `true`. With the default, includes are read by an automatic reload on the first `Present` after `[System] config_initialization_delay` seconds (default `0`). With `false`, or with a negative delay, they are read at the first device or factory call. See [System settings](settings/system.md).
- `d3dx.ini` is read once at the first device or factory call. Settings from included files arrive with the automatic reload, too late for the first device and swap chain, so put keys such as the `[Device]` size in `d3dx.ini`.
- Some `[Logging]`, `[System]` and `[Input]` keys are read before the included files and work only in `d3dx.ini`. In an included file they give a warning.
