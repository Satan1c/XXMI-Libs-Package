# Variables

Variables store values that can be assigned and referenced by INI scripts.

## Variable Declaration

Only `[Constants]` declares global variables. Global variables can be initialized using expressions. Expressions are evaluated when the declaration is parsed.

```ini
[Constants]
global $foo = 1
global $bar = $foo + 1

[CommandListFoo]
local $var = $bar + 1
```

The value of `$foo` is evaluated at parse time, and the resulting value is assigned to `$bar`.

- A name is `$` and a letter or `_`, then letters, digits or `_`. The case of the letters does not matter.
- `persist` and `locked` are added to `global`, in any order: `global persist $x = 1`, `global locked $y = 2`. They do not work without `global`.
- An initializer can use literals, functions, globals declared before it, and the operands `time`, `frame_time` and `frame_number`. IniParams, `effective_dpi`, sound properties, `res_width` and `res_height` do not work there.
- If the initializer cannot be evaluated during the load, the variable is not declared and a warning is logged.
- Declaring a global again logs `Redeclaration of <name>` and keeps the first declaration.
- Do not combine `persist` with `locked`: a saved value cannot be assigned to a locked variable.

Section options that take a number or a boolean also accept expressions with variables. They are evaluated once, when the INI loads, so a later change of a variable has no effect on them. The settings sections of `d3dx.ini`, such as `[System]`, `[Rendering]` and `[Hunting]`, are read before `[Constants]` and cannot use variables. The `match_` options have [their own syntax](../filters/match-syntax.md). The `condition` of a `[Key]` or `[Preset]` section is evaluated at run time.

## Scope

- A `global` variable can be read and assigned from any command list.
- A `local` variable exists only in the scope that declares it. Local variables are shared between pre and post command lists. A `local` without an initializer is set to `0` each time its line runs.
- A `local` with the name of a global hides the global and logs a notice. Declaring a local again in the same scope, or in a scope inside it, is an error: `Illegal redeclaration of local variable`. Separate scopes, such as the `if` and `else` branches, can use the same name.
- Using a name that was never declared is an error, and the line is rejected:
  - in an expression, or as the target of a compound assignment: `Variable not recognized: $x`, followed by the rest of the expression
  - as the target of `=` in a command list: `Unrecognised entry: $x = 1`
  - as a `Store` destination: `Unknown variable: $x`
  - as a target in `[Key]` or `[Preset]`: `Unknown global variable: $x`
- In a namespaced INI file, `$name` reads the file's own global first, then the plain global with that name.

### Variables of Another Namespace

`$\namespace\name` reads or assigns a global that belongs to another namespace. A plain `$name` never finds it.

The namespace of an included file is its path relative to the install folder, such as `Mods\MyMod\mod.ini`. A `namespace` line before the first section replaces it. See [Namespaces](../sections/file-structure.md#namespaces).

This file declares the variable:

```ini
namespace = Mods\Shared

[Constants]
global $enabled = 1
```

Any other file can read and assign it:

```ini
[CommandListHideOnce]
if $\Mods\Shared\enabled == 1
    $\Mods\Shared\enabled = 0
endif
```

- The case of the letters does not matter.
- The first part of the namespace can hold any character. The parts after it can hold only letters, digits, `_` and `.`. If a folder or file name in the path has a space or a `-`, set a `namespace` without them.
- If no loaded file declares the variable, the line is rejected.

## Reload and Persistence

- Each config load declares the globals again and sets them from their initializers. Without an initializer, a global is `0`. A reload (`reload_config`, F10 in the default `d3dx.ini`) therefore resets every runtime change to a non-persistent global.
- A `persist` global keeps its value across a reload. Its changed value is saved to `d3dx_user.ini` before the reload, and the saved value is applied again after it.
- Saved values are applied after all initializers were evaluated. `global $b = $a` therefore uses the declared value of a persistent `$a`, not the saved one. To derive a value from a saved one, assign it on a `post` line in `[Constants]`: `post $b = $a`.
- Changed persistent values are saved before each reload and every `settings_auto_save_interval` seconds. The interval is in `[System]` and is 60 seconds by default. A save writes only when a persistent value changed since the last save. The DLL does not save when the game exits, so changes since the last save are lost.

See [persistent variables](../../../common/persistent-variables.md) for the saved file.

## Locked Variables

The `locked` keyword prevents a variable from being used as an assignment target.

For example:

```ini
global locked $var = 1.23
```

The variable can still be read as a value:

```ini
$x = $var + 1
```

but cannot be assigned a new value after its declaration. An assignment fails and logs `Unable to assign value to <locked> variable: <token>`:

```ini
; Rejected with a warning
$var = 1
```

A locked variable is useful when a value should be initialized once and then treated as read-only.

## Pool Variables

Variables can also be stored in [pools](../pools/README.md) and accessed by index or key instead of by name:

```ini
$PoolFoo[$index] = $PoolFoo[$index] + 1
```

See [Pools → Variables](../pools/variables.md) for details.
