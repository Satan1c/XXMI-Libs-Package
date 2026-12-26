# Getting Started

This guide builds a small mod that changes a value when you press a key.
It shows the folder layout, the first section types, and how to check that XXMI loaded the mod.

## What you will build

A mod folder with one INI file. Pressing Z toggles the global variable `$strength` between `1.0` and `0.0`.
Nothing on screen changes yet. The [variants guide](toggles-and-variants.md) shows how a shader reads a variable.

## What you need

- A game that loads the XXMI DLL. Install it with your launcher. This guide assumes the game already loads the DLL.
- The `d3dx.ini` file from the package, in the same folder as the DLL.
- A plain text editor.

## Steps

### 1. Turn on logging

Open `d3dx.ini` and set the log level in `[Logging]`:

```ini
[Logging]
log_level = info
```

The sample `d3dx.ini` sets `log_level = disabled`, so no log file is written.
`info` writes the sections as they load, which is how you check the mod in step 4.
See [logging](../common/logging.md) for the other levels.

### 2. Create the mod folder

Create `Mods/MyFirstMod/mod.ini` next to `d3dx.ini`:

```ini
[Constants]
global $strength = 1.0

[KeyToggleStrength]
Key = z
type = toggle
$strength = 0.0
```

- `[Constants]` declares `$strength` with `global`. Only global variables can be set from a key section.
- `[KeyToggleStrength]` is a key section. Its name starts with `Key`, so the parser reads it as a key binding.
- `Key = z` binds the key. See [key bindings](../common/key-bindings.md) for the key names.
- `type = toggle` sets `$strength` to `0.0` on the first press and restores `1.0` on the next press.

The sample `d3dx.ini` has `[Include] include_recursive = Mods`, so XXMI reads every `.ini` file under `Mods`.
It skips files and folders whose names start with `DISABLED`, and `desktop.ini`.

### 3. Start the game

Start the game through the launcher. XXMI writes `d3d11_log.txt` in the DLL folder.
The log is overwritten on each run, so copy it before you start the game again if you need the old one.

### 4. Check the log

Open `d3d11_log.txt` and search for `ToggleStrength]`.
The section name is logged with its file path in front, such as `[Key\Mods\MyFirstMod\mod.ini\ToggleStrength]`.
If the line is there, XXMI read the section.

### 5. Press Z

Press Z in the game. The value changes between `1.0` and `0.0` on each press.
You cannot see the value yet, because nothing reads it.

## Common mistakes

- **No log file.** `log_level` is still `disabled`, or the game was not started with XXMI.
- **The section is not in the log.** The file is outside `Mods`, it does not have the `.ini` extension, or its name or a folder name above it starts with `DISABLED`.
- **The key does nothing.** The section name does not start with `Key`, or `Key` is missing from the section.
- **The log says that `$strength` is unknown.** `[Constants]` does not declare it with `global`.

## Reference

- [Configuration](../common/configuration.md)
- [Key bindings](../common/key-bindings.md)
- [Constants and Present](../scripting/ini/sections/constants-and-present.md)
- [Logging](../common/logging.md)
