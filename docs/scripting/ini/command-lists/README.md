# Command Lists

## Recursion Limit

The command-list recursion limit is increased to **256**, from the original 3DMigoto limit of **64**.

With the additional INI runtime features implemented in the XXMI DLL, the original limit is likely to be reached by legitimate usage.

The limit applies to nested command-list execution and prevents excessively deep or accidental infinitely recursive command-lists. A list beyond the limit is skipped, and the overlay shows `Command list recursion limit exceeded! Circular reference?`.

## Execution Limit

`max_executions_per_frame` in a `[CustomShader*]` section limits how many times per frame that custom shader runs. Further runs in the same frame are skipped, together with the commands in its section. The default is `0`, which is no limit.

```ini
[CustomShaderBlur]
max_executions_per_frame = 1
```

## Proxy Command Lists

Command lists support **proxying by reference**, similar to copy-by-reference for resources.

A proxy command list acts as an entry point to another command list. When executed, it transparently forwards execution to the referenced command list without copying its commands.

This is especially useful for **running commands from other namespaces while maintaining scope isolation**. A command list can expose a small, stable interface to functionality implemented elsewhere, without requiring the caller to directly access or depend on the target namespace's internal command lists.

This makes proxy command lists useful for:

* **Scope isolation** — keep implementation details contained within another namespace.
* **Stable entry points** — callers can depend on a local command-list name even if the underlying implementation changes.
* **Callbacks** — expose a command-list entry point whose implementation can be redirected at runtime.
* **Composition** — connect command lists from different namespaces without duplicating their commands.
* **Chaining** — redirect through multiple proxy layers when necessary.

The proxy does not copy the target command list. It only redirects execution to it. If the referenced command list is a proxy at that moment, the new proxy takes its target instead, and does not follow later changes of that proxy.

### Set Proxy Reference

A command list reference can be assigned to another command list:

```ini
CommandListA = ref CommandListB
```

After assignment above, when `CommandListA` is run, it executes `CommandListB` instead:

```ini
; Runs CommandListB
Run = CommandListA
```

If `CommandListA` already contains its own commands, those commands will not be executed as long as the proxy reference is active.

> Non-empty CommandList from different namespace cannot be overridden this way. This also holds in `[Constants]`.

### Clear Proxy Reference

A proxy reference can be cleared by assigning `null`:

```ini
CommandListA = null
```

A mistyped command list name does not clear it: the line is rejected with `Unrecognised entry`.

After the proxy reference is cleared, `CommandListA` behaves normally again:

```ini
; Runs CommandListA
Run = CommandListA
```

If `CommandListA` contains its own commands, clearing the proxy reference makes those commands runnable again.

### Chaining

Proxy command lists can be chained:

```ini
CommandListA = ref CommandListB
CommandListB = ref CommandListC
```

Running `CommandListA` follows the chain and ultimately executes `CommandListC`:

```ini
; Runs CommandListC
Run = CommandListA
```

The order matters. If `CommandListB` already points to `CommandListC`, `CommandListA = ref CommandListB` points `CommandListA` at `CommandListC`. A later change of `CommandListB` then does not reach `CommandListA`.

This makes command-list indirection useful for building callback-based APIs, where a command list can serve as a stable entry point while its implementation is redirected or replaced elsewhere.

### Save and Replace a Reference

An unprefixed `ref` line runs in both the pre and the post list. To save a reference and replace it, put `pre` on both lines:

```ini
[CommandListSwap]
pre CommandListSaved = ref CommandListHook
pre CommandListHook = ref CommandListMine
```

`CommandListHook` must already be a reference. Otherwise `CommandListSaved` follows the later change of `CommandListHook`. To put the saved reference back, use `post CommandListHook = ref CommandListSaved`. If the hook had no reference, use `post CommandListHook = null` instead.

### Circular References

Daisy-chains are validated automatically at runtime.

If a proxy assignment would create a circular reference, the assignment is treated as a **no-op**. This prevents future `Run` calls from following the chain indefinitely. The overlay shows the notice `Ignoring cyclic command list reference` once.

For example:

```ini
CommandListA = ref CommandListB
; Would create a circular reference
CommandListB = ref CommandListA
```

The second assignment effectively short-circuits, so the assignment is ignored:

```ini
CommandListB = ref CommandListA
; No-op
```

Therefore:

```ini
Run = CommandListA
; Runs CommandListB
```

The proxy resolution stops safely rather than looping between `CommandListA` and `CommandListB`.

This also applies to longer chains. For example:

```ini
CommandListA = ref CommandListB
CommandListB = ref CommandListC
; No-op
CommandListC = ref CommandListA
```

The circular reference creation is avoided, leaving the already-established chain intact.

See [Command List Callbacks](../examples/command-list-callbacks.md) for a practical example.
