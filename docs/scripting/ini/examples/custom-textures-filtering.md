# Custom Textures Filtering

This example replaces a pixel shader texture when its perceptual hash (dHash) is close to the hash of a replacement texture. It follows the idea of the built-in texture filtering strategy described in [Texture filtering](../filters/texture-filtering.md), but written in INI with a loop over the slots.

```ini
[Constants]
global $slot_id = 0
global $last_slot_id = 0
; Maximum Hamming distance that still counts as a match, out of 64 bits.
global $hamming_threshold = 16

[FilterTexture]
; Replace with the dHash of the texture to match.
match_dhash = 0123456789abcdef

[ResourceTexture]
filename = replacement.dds

[TextureOverrideCharacter]
hash = 12345678
Run = CommandListFilterSlots

[CommandListFilterSlots]
$slot_id = ps->srv_first_slot
$last_slot_id = ps->srv_last_slot
if $slot_id >= 0
    Run = CommandListFilterSlot
endif

[CommandListFilterSlot]
if ps-t[$slot_id]->Format == FilterTexture->Format
    if ps-t[$slot_id]->HammingDistance(FilterTexture) <= $hamming_threshold
        ps-t[$slot_id] = ref ResourceTexture
    endif
endif
$slot_id = $slot_id + 1
if $slot_id <= $last_slot_id
    Run = CommandListFilterSlot
endif
```

## How it works

* `[FilterTexture]` declares the filter that holds the dHash to match. `match_dhash` takes the hash as hexadecimal digits.
* `[ResourceTexture]` is the replacement texture. Its `filename` is read from the mod folder.
* `ps->srv_first_slot` and `ps->srv_last_slot` give the first and the last pixel shader slot that the current shader uses. The loop walks the slots between them.
* `ps-t[$slot_id]->HammingDistance(FilterTexture)` compares the texture in the slot with the filter's hash. The distance counts the differing bits, so `0` is an exact match and `64` shares no bits.
* `ps-t[$slot_id] = ref ResourceTexture` replaces the texture when the distance is within `$hamming_threshold`.
* `Run = CommandListFilterSlot` inside its own section repeats the check for each slot.

This version replaces the texture in each matching slot. It does not restore the game's textures after the draw. To restore them, capture the slots with the method in [Slot range capture](slot-range-capture.md).

## Adapting it

* Lower `$hamming_threshold` to accept only closer matches, and raise it to accept more variants.
* Compare `ps-t[$slot_id]->Width` or other metadata in the same `if` to narrow the match.

## Related reference

* [Texture filtering](../filters/texture-filtering.md)
* [Filter declaration](../filters/filter-declaration.md)
* [Slot indexing](../resources/slot-indexing.md)
