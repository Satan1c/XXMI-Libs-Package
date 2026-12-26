# Slot Scan

A shader binds its textures in a different order for each material. This example finds the slot that holds the `R16G16B16A16_FLOAT` texture. A [dynamic slot index](../resources/slot-indexing.md#dynamic-slot-index) reads the slot by number, and a recursive command list turns that into a loop.

```ini
[Constants]
global $slot = -1
global $i = 0

[ResourceNormals]

[ShaderOverrideMaterial]
; Placeholder: the hash of the shader that draws the material.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideMaterial]
; Placeholder: the hash of the material's index buffer.
hash = 12345678
pre Run = CommandListScanSlots

[CommandListScanSlots]
$slot = -1
$i = 0
Run = CommandListFindSlot

if $slot >= 0
    ResourceNormals = ref ps-t[$slot]
endif

[CommandListFindSlot]
if ps-t[$i]->Format == DXGI_FORMAT_R16G16B16A16_FLOAT
    $slot = $i
else
    $i = $i + 1
    if $i < 16
        Run = CommandListFindSlot
    endif
endif
```

The hashes are placeholders. Replace them with the hashes from your own frame analysis.

## How it works

* `[ShaderOverrideMaterial]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideMaterial]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `pre` limits the scan to the time before the draw. Without a prefix, `Run` also runs the post part of the list after the draw.
* `[CommandListScanSlots]` resets `$slot` and `$i`, then starts the search. `$slot` stays `-1` when no slot matches.
* `ps-t[$i]->Format` reads the format of the texture bound to slot `$i` and compares it with a `DXGI_FORMAT` name. An empty slot returns a negative [error value](../resources/resource-metadata.md#error-values), which never matches.
* `[CommandListFindSlot]` runs itself for the next slot until a match is found or `$i` reaches `16`. Each level counts against the [recursion limit](../command-lists/README.md#recursion-limit) of 256, so a scan over all 128 `t` slots is still within bounds.
* `ResourceNormals = ref ps-t[$slot]` uses the found slot number directly in a reference.

## Other Metadata

The same loop works with any per-slot metadata. For example, `ps-t[$i]->Width` finds the widest texture. Here the scan always visits every slot:

```ini
[Constants]
global $i = 0
global $widest_slot = -1
global $widest_width = 0

[CommandListFindWidest]
$i = 0
$widest_slot = -1
$widest_width = 0
Run = CommandListCompareWidth

[CommandListCompareWidth]
if ps-t[$i]->Width > $widest_width
    $widest_slot = $i
    $widest_width = ps-t[$i]->Width
endif

$i = $i + 1
if $i < 16
    Run = CommandListCompareWidth
endif
```

`@ps-t[$i]` is the [identity](../resources/resource-metadata.md#resource-identity-) of the resource in the slot. Use it as the test in `[CommandListFindSlot]` to find the slot that a known resource is bound to:

```ini
if @ps-t[$i] == @ResourceFoo
    $slot = $i
endif
```

Both sides are `0` when nothing is there, so also check `@ResourceFoo != 0` if the resource can be empty.

Each `ps-t[$i]->` read queries the bound Direct3D 11 resource again, because its slot index is an expression. When the slot layout is stable, keep the result in a variable instead of scanning on every draw.

## Adapting it

* Raise the `16` to scan more slots.
* Change the format, or combine it with other metadata such as `ps-t[$i]->Width` in the same `if`.

## Related reference

* [Slot indexing](../resources/slot-indexing.md)
* [Resource metadata](../resources/resource-metadata.md)
* [Command lists](../command-lists/README.md)
