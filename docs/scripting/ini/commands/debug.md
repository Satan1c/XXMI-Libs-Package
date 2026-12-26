# Frame Analysis Commands

`analyse_options` and `Dump` control frame analysis. See [frame analysis](../../../common/frame-analysis.md) for the option list and the output. Both commands work only during frame analysis. They are removed when the INI loads if `hunting` is `0` or no frame analysis key is set.

## Analyse Options

```ini
analyse_options = dump_rt jps
```

The value is a list of space-separated option words, and each word sets one option. The words are listed in [frame analysis options](../../../common/frame-analysis.md#options). An unknown word produces `WARNING: Unknown option: <word>`. The command goes to the pre list by default.

In a command list, `analyse_options` sets the options for the next draw call of the analysis in progress. Add `persist` to keep them for every later draw call. In `[Hunting]`, it sets the options for every analysis. Words that no longer work are listed in [deprecated](../deprecated.md).

## Dump

```ini
Dump = dump_rt dds PoolFoo[$index]
```

`Dump` takes option words, then one resource target. The option words are the same as for `analyse_options`. The target can be any [resource target](copy.md#targets) that a copy source accepts: a slot such as `ps-t0`, a slot range, a custom resource, a pool element or a pool range. A whole pool is rejected.

The file name contains `[section]-target`, with the target as written. Characters that are reserved in file names (`<>:"/\|?*`) become `_`. A slot range or a pool range adds `-` and the index to the name. The name also starts with the draw call number and a dump counter, and ends with the resource hash when the resource has one.

`Dump` goes to the pre list by default.
