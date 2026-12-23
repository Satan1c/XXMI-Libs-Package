# File Structure

How the parser reads an INI file: headers, keys, comments, the preamble, includes and namespaces.

## Sections

A section starts with a header line such as `[Name]`. The name ends at the first `]`, and any text after it on the same line is ignored. Keys below a header belong to that section until the next header.

## Keys

A key line has the form `key = value`. Section names and key names are case-insensitive.

- A key that appears twice in one section keeps its first value and logs a `Duplicate key found` warning. Three cases allow repeats without a warning: command-list sections keep every line, the `key` and `back` keys of Key sections may repeat, and any key in an `[Include]` section may repeat. In an included file, the later value replaces the earlier one.
- A key with an empty value (`key =`) is dropped with a `No value found` warning.
- A line without `=` is dropped with a `Malformed line` warning. Command-list sections, ShaderRegex sections and Profile accept such lines as command or pattern text.

## Comments

A line whose first non-blank character is `;` is a comment. A `;` later in a line does not start a comment.

```ini
; This line is ignored.
[TextureOverrideExample]
hash = 0123abcd
```

## Preamble

Lines before the first section can set two keys:

- `condition = expression`: evaluated when the file loads. When the expression is false, the rest of the file is not read. The expression can hold only constants, such as `0` or `1`. With a variable or another value that is known only at run time, the parser logs a warning and does not read the rest of the file.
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

An `[Include...]` section lists more files to read. The keys are described in [Configuration](../../../common/configuration.md). A file that an `include` line names a second time logs a `File included multiple times` warning and is skipped. Files found by `include_recursive` are not checked for this.

## Namespaces

Each included file has a namespace: its path relative to the install folder. A section with a prefix, such as `[TextureOverride...]`, gets the namespace added to its internal name, so two files can each define a section with the same name.

Global sections, such as `[Rendering]` or `[Present]`, do not get a namespace. In an included file they merge into the existing section, and a key that is already set takes the value from the file read later. In the main file, a duplicate global section logs a `Duplicate section found` warning, and the later one is dropped.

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
