# Conditional Draw

The mod changes the vertex buffer of a draw only when the draw has a given index count. Draws with other index counts are left unchanged, and draws with unknown counts are skipped.

```ini
[TextureOverrideBody]
hash = 12345678
Run = CommandListChooseBody

[CommandListChooseBody]
if index_count == 300
    vb0 = ref ResourceBodyLow
elif index_count == 600
    vb0 = ref ResourceBodyHigh
else
    handling = skip
endif
```

## How it works

* `index_count` is the index count of the draw call that is running. Its value comes from the draw state, so it changes for each draw.
* `if` and `elif` compare the count with each value. The first match wins.
* `vb0 = ref ...` binds a different vertex buffer for each count.
* The `else` branch skips draws with any other count.

## Adapting it

* Use the index counts from your frame analysis. Add an `elif` for each count.
* Replace `handling = skip` with a `Run` to a fallback command list if the draw should not be skipped.

## Related reference

* [Operands](../expressions/operands.md)
* [Flow control](../commands/flow.md)
* [Commands](../commands/README.md)
