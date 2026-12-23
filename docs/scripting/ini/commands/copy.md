# Resource Copies and Clear

## Copy Syntax

A copy line assigns a source to a target. The source is a resource target, a custom resource or a command list reference. Options can appear before or after the source:

```ini
ps-t0 = ResourceFoo
vs-cb0 = copy ResourceBar
o0 = ref ps-t1
ps-t0 = copy PoolFoo[$index]
```

Targets are slots such as `ps-t0`, `vs-cb0` and `o0`, custom resources such as `ResourceFoo`, and pool elements such as `PoolFoo[$index]`. See [resources](../resources/README.md) and [pools](../pools/README.md) for the full target syntax.

## Copy Type

When no option names the copy type, the type is chosen from the two sides:

| Destination | Source | Type |
| --- | --- | --- |
| Custom resource or pool element | any | `copy` |
| Render target | any | `ref` |
| Any | custom resource | `ref` |
| Same target type as the destination | same target type | `ref` |
| Shader resource slot (`s-t`) | `iniparams`, `cursor_mask`, `cursor_color` | `ref` |
| Any other | any other | `copy` |

The rows apply from top to bottom. The first row that matches sets the type.

## Options

| Option | Effect |
| --- | --- |
| `copy` | Forces a copy. |
| `ref`, `reference` | Forces a reference. |
| `copy_desc`, `copy_description` | Recreates the destination from the source description and copies no data. |
| `unless_null` | Leaves the destination unchanged when the source is null. Without it, a null source clears the destination. |
| `set_viewport` | Sets the viewport from the destination resource. |
| `no_view_cache` | Does not use the view cache for this copy. |
| `raw` | Forces a raw view. |
| `mono` | Accepted by the parser, but has no effect on resource copies. Filter pool stores reject it. |

The options also work when either side is a pool element or a pool range. The exceptions are:

- A store into a [filter pool](../pools/filter-pools.md#storing), such as `PoolIcons[Filter.Name] = ref ResourceFoo`, rejects `copy`, `copy_desc`, `unless_null`, `mono`, `set_viewport`, `no_view_cache` and `raw`.
- An assignment between [whole pools](../pools/pool-operations.md) takes only `ref` or `copy_desc`.

Unknown words are skipped and the line still applies. The parser warns about each unknown word except the first and the last, then logs `Resource copy source contains invalid options`.

## Clear

`clear` clears a view. It takes one target and up to four values. The words `int`, `depth` and `stencil` can appear anywhere on the line:

```ini
clear = o0 1.0 0.5 0.0 1.0
clear = od depth stencil 1 0
```

- The target is any target that a copy source accepts. Ranges are rejected.
- A value is a float or a hexadecimal integer such as `0x10`.
- `int` makes the clear use integer values. A hexadecimal value does the same.
- The last value fills the channels after it, so one value fills all four.
- The first value is the depth and the second value is the stencil. With only the `stencil` word, the first value is the stencil.
- Without values, the clear uses 0.
- Without `depth` or `stencil`, a depth stencil view clears both.

`clear` goes to the pre list by default.

## Targets

| Form | Target |
| --- | --- |
| `ps-t0`, `vs-cb13`, `cs-u0` | Shader slot: stage letters `v`, `h`, `d`, `g`, `p` or `c`, then `s-t`, `s-u` (pixel and compute only) or `s-cb`, then the slot number. |
| `ps-t[$i]`, `ps-t[$a:$b]` | Indexed slot. A range is accepted only for `s-t`, `s-u` and `s-cb`. |
| `o0` to `o7` | Render target. |
| `od` | Depth stencil. |
| `vb0`, `ib`, `so0` | Vertex buffer, index buffer and stream output slot. |
| `bb`, `r_bb`, `f_bb` | Swap chain buffers. Source only. |
| `null` | Empty target. Source only. |
| `this` | The target that the running `checktextureoverride` is checking. See below. |
| `iniparams`, `cursor_mask`, `cursor_color` | Built-in data. Source only. |

`this` is accepted in any section, but it has a value only in the command lists that `checktextureoverride` runs, such as a `[TextureOverride]` section. There it is the slot or pool element being checked, and in a range each element in turn. A bind to `this` outside those lists is skipped and logged.

Targets are case-insensitive in command lists.

A resource target can read a member with `->`, such as `ResourceFoo->width`. The members are listed in [resource metadata](../resources/resource-metadata.md).

## Example

This shader section copies `ps-t0` into a custom resource before the draw, then binds the copy to `ps-t1`:

```ini
[ResourceBlurSource]

[ShaderOverrideBlur]
hash = 2222bbbb3333cccc
ResourceBlurSource = copy ps-t0
ps-t1 = ResourceBlurSource
```

`copy` is the default for a custom resource destination, so the word can be left out. It is written here to show the option. Each draw repeats the copy, and the custom resource keeps its own data, so a later change to `ps-t0` by the game does not change `ps-t1`.
