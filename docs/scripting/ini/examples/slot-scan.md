# Slot Scan

A shader binds its textures in a different order for each material. This example finds the slot that holds a `R16G16B16A16_FLOAT` texture. A [dynamic slot index](../resources/slot-indexing.md#dynamic-slot-index) reads the slot by number, and a recursive command list turns that into a loop.

```ini
[Constants]
global $slot = -1
global $i = 0

[TextureOverrideMaterial]
hash = 12345678
Run = CommandListScanSlots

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

## How it works

* `[CommandListScanSlots]` resets `$slot` and `$i`, then starts the search. `$slot` stays `-1` when no slot matches.
* `ps-t[$i]->Format` reads the format of the texture bound to slot `$i`. The result is compared with a [DXGI_FORMAT literal](../expressions/literals.md#dxgi_format-enum-literals).
* `[CommandListFindSlot]` calls itself with the next slot until a match is found or `$i` reaches `16`. Recursion stops at the limit in the [command lists](../command-lists/README.md) reference, so keep the scan range small.
* `ResourceNormals = ref ps-t[$slot]` uses the found slot number directly in a reference.

## Other Metadata

The same loop works with any per-slot metadata. For example, `ps-t[$i]->Width` finds the widest texture:

```ini
; Declare $widest_slot and $widest_width as global variables first.
if ps-t[$i]->Width > $widest_width
    $widest_slot = $i
    $widest_width = ps-t[$i]->Width
endif
```

Each metadata read queries the bound resource. Cache the result in a variable when the slot layout is stable, instead of scanning on every draw.

## Related reference

* [Slot indexing](../resources/slot-indexing.md)
* [Resource metadata](../resources/resource-metadata.md)
* [Command lists](../command-lists/README.md)
