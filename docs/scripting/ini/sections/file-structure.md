# File Structure

How the parser reads an INI file: headers, keys, comments, the preamble, includes and namespaces.

## Sections

A section starts with a header line such as `[Name]`. The name ends at the first `]`, and any text after it on the same line is ignored. Without a `]`, the rest of the line is the name. Spaces around the name are removed. An empty name logs `Empty section name`, and the lines below it are dropped. Keys below a header belong to that section until the next header.

## Keys

A key line has the form `key = value`. Section names and key names are case-insensitive.

- A key that appears twice in one section keeps its first value and logs a `Duplicate key found` warning. Three cases allow repeats without a warning: command-list sections keep every line, the `key` and `back` keys of Key sections may repeat, and any key may repeat in a section whose name starts with `Include`. In a command-list section, a repeated setting key such as `hash` keeps its first value and logs `Duplicate non-command list key found`. In a global section of an included file, such as `[Rendering]`, the later value replaces the earlier one.
- A key with an empty value (`key =`) is dropped with a `No value found` warning.
- A line without `=` is dropped with a `Malformed line` warning. Command-list sections and ShaderRegex sections accept such lines as command or pattern text.

## Comments

A line whose first non-blank character is `;` is a comment. A `;` later in a line does not start a comment.

```ini
; This line is ignored.
[TextureOverrideExample]
hash = 0123abcd
```

## Preamble

Lines before the first section can set two keys:

- `condition = expression`: evaluated when the file loads. When the expression is false, the rest of the file is not read. The expression can hold only constants, such as `0` or `1`, and `random`, which is drawn once at each load. With a variable or another value that is known only at run time, the parser logs `Include condition could not be statically evaluated` and does not read the rest of the file.
- `namespace = name`: sets the namespace for the file's sections, replacing the path-based default described below.

Any other line before the first section logs an `Entry outside of section` warning.

```ini
namespace = MyMod
condition = 1

[TextureOverrideExample]
hash = 0123abcd
```

The expression syntax is described in [Expressions](../expressions/README.md).

## Includes

An `[Include...]` section lists more files to read. The keys are described in [Configuration](../../../common/configuration.md). Each file is read once, also when both `include` and `include_recursive` find it. An `include` or `include_recursive` line that names the same path a second time logs a `File included multiple times` warning.

Files are read in this order: `d3dx.ini`, the files of its `[Include...]` sections in section name order, the files that those files include, and the `user_config` file last. With `skip_early_includes_load` on (the default), only `d3dx.ini` is read at launch. The other files are read at the first reload. A negative `config_initialization_delay` turns that reload off, and included files are then read at launch. See [System settings](../../../common/settings/system.md).

## Namespaces

Each included file has a namespace: its path relative to the install folder. A section with a prefix, such as `[TextureOverride...]`, gets the namespace added to its internal name, so two files can each define a section with the same name.

Global sections, such as `[Rendering]` or `[Present]`, do not get a namespace. In an included file they merge into the existing section. For settings, the value from the file read later is used. For command lists such as `[Present]`, `[Constants]` and the Clear sections, the lines of every file are kept and run in the order the files are read. Keys that are read before the included files, such as `[Logging] calls`, are ignored there with a warning.

A repeated section logs a `Duplicate section found` warning, and the later one is dropped. Its lines log `Entry outside of section`. This applies to every section in the main file, and to sections with a prefix in files that share a namespace.

## Example

Minimal:

```ini
[TextureOverrideExample]
hash = 0123abcd
```

Realistic: a mod file with a fixed namespace. Change `condition` to `0` to turn the whole file off.

```ini
; MyMod/MyMod.ini
namespace = MyMod
condition = 1

[TextureOverrideHair]
hash = 5f0a3c21
match_priority = 1
```

The namespace keeps the section's internal name unique. If another mod also defines `[TextureOverrideHair]`, the two names do not clash.
