# Custom Textures Filtering

This example replaces the pixel shader texture whose perceptual hash (dHash) is closest to a reference hash. It is an unoptimized INI equivalent of the strategy built into the DLL, which the [Texture filtering](../filters/texture-filtering.md) page describes. Use the built-in strategy in a real mod. The INI version shows how the matching works, and it is a starting point for a strategy of your own.

`$use_dll_strategy` switches between the two versions.

```ini
[Constants]
; 1 uses the strategy built into the DLL, 0 uses the INI version below.
global $use_dll_strategy = 0
global $slot_id = 0
global $last_slot_id = 0
global $best_hamming_distance = 0

[FilterTexture]
; Placeholder: the dHash and the format of the texture to replace.
match_dhash = 0123456789abcdef
match_format = BC7_UNORM
match_confidence = 0.75

[ResourceTexture]
filename = replacement.dds

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
Run = CommandListSnapshotInitialTextures
Run = CommandListOverrideBestMatchingTexture
; After the draw, bind the game's textures again.
post Run = CommandListRestoreInitialTextures


; ------------------------------------------------------------------------------
; - TEXTURE SLOTS ITERATION HELPER
; ------------------------------------------------------------------------------

; Runs once for each texture slot that the current pixel shader uses.
; It is empty, and the lists below point it at their own command lists.
[CommandListCallback_OnTextureSlot]

[CommandListIterateTextureSlots]
$slot_id = ps->srv_first_slot
$last_slot_id = ps->srv_last_slot
if $slot_id >= 0
    Run = CommandList_IterateTextureSlotsRecursive_Internal
endif

[CommandList_IterateTextureSlotsRecursive_Internal]
if ps->srv_type($slot_id) > 0
    Run = CommandListCallback_OnTextureSlot
endif
$slot_id = $slot_id + 1
if $slot_id <= $last_slot_id
    Run = CommandList_IterateTextureSlotsRecursive_Internal
endif


; ------------------------------------------------------------------------------
; - INITIAL TEXTURES SNAPSHOTTING
; ------------------------------------------------------------------------------

; Stores the original texture reference for each pixel-shader texture slot.
;
; The INI var of each entry ($PoolInitialTextures) also tracks the best Hamming distance found for that slot.
;
; A value of 65 means that no valid match has been recorded yet.
[PoolInitialTextures]
pool_size = 128
pool_element_type_switch_reset = 0


; Stores the Hamming distance calculated for each slot during the current matching pass.
; A value of 65 indicates that no valid distance was calculated.
[PoolHammingDistances]
pool_size = 128


; Save the current texture reference and reset the slot's best-match distance.
[CommandListSnapshotInitialTexture]
PoolInitialTextures[$slot_id] = ref ps-t[$slot_id]
$PoolInitialTextures[$slot_id] = 65

; Snapshot the original texture references for all texture slots used by the current pixel shader.
[CommandListSnapshotInitialTextures]
if $use_dll_strategy
    Run = SnapshotInitialTextures
else
    CommandListCallback_OnTextureSlot = ref CommandListSnapshotInitialTexture
    Run = CommandListIterateTextureSlots
endif


; Restore the texture reference saved by the most recent snapshot.
; Also reset the slot's best-match distance, so earlier results do not affect a later override pass.
[CommandListRestoreInitialTexture]
ps-t[$slot_id] = ref PoolInitialTextures[$slot_id]
$PoolInitialTextures[$slot_id] = 65

; Restore the original textures in all texture slots used by the current pixel shader.
[CommandListRestoreInitialTextures]
if $use_dll_strategy
    Run = RestoreInitialTextures
else
    CommandListCallback_OnTextureSlot = ref CommandListRestoreInitialTexture
    Run = CommandListIterateTextureSlots
endif


; ------------------------------------------------------------------------------
; - REPLACEMENT STRATEGY IMPLEMENTATION
; ------------------------------------------------------------------------------

; Overrides best matching texture with ResourceTexture across all ps-t slots declared by the current pixel shader.
;
; Matching is based on Hamming distance between dhash of texture in ps-t slot and `match_dhash` of FilterTexture.
; Hamming distance can be read as "visual similarity", where Hamming distance of 0 is 100% similarity, and 64 is 0%.
; Default matching threshold is Hamming distance of 16 (75% similarity), and can be adjusted via `match_confidence` of FilterTexture.
[CommandListOverrideBestMatchingTexture]
if $use_dll_strategy
    ps-t[FilterTexture] = ref ResourceTexture
else
    ; Maximum acceptable Hamming distance.
    ; A 64-bit hash has a possible distance of 0-64:
    ;   0  = identical hashes
    ;   16 = 75% bit agreement
    ;   64 = no matching bits
    ; The threshold is inclusive: a distance equal to this value is accepted.
    local $hamming_threshold = 64 - 64 * FilterTexture->Confidence

    ; PASS 1. Calculate Hamming distances between `match_dhash` of FilterTexture and texture in each ps-t slot.
    ; The smallest Hamming distance will be stored in $best_hamming_distance.
    $best_hamming_distance = 65
    CommandListCallback_OnTextureSlot = ref CommandListCalculateHammingDistance
    Run = CommandListIterateTextureSlots

    ; PASS 2. Replace textures in ps-t slots with ResourceTexture when their Hamming distance is equal to $best_hamming_distance.
    if $best_hamming_distance <= $hamming_threshold
        CommandListCallback_OnTextureSlot = ref CommandListOverrideMatchingTexture
        Run = CommandListIterateTextureSlots
    endif
endif


; Calculate the Hamming distance between the original texture in the current slot and FilterTexture.
;
; Only textures with a matching format are compared.
; A negative distance indicates that the comparison failed or produced an invalid result.
;
; The calculated distance is saved per slot.
; The smallest valid distance across all slots is stored in $best_hamming_distance.
[CommandListCalculateHammingDistance]
local $hamming_distance = 65
if ps-t[$slot_id]->Format == FilterTexture->Format
    ; Compare the original texture in this slot with the reference dHash.
    $hamming_distance = PoolInitialTextures[$slot_id]->HammingDistance(FilterTexture)
    ; Treat an invalid comparison as an unavailable match.
    if $hamming_distance < 0
        $hamming_distance = 65
    ; Keep track of the best distance across all slots.
    elif $hamming_distance < $best_hamming_distance
        $best_hamming_distance = $hamming_distance
    endif
endif
; Store this slot's result for the second pass.
$PoolHammingDistances[$slot_id] = $hamming_distance


; Replace the texture in the current slot if:
;   1. Its distance equals the best distance found across all slots.
;   2. Its distance improves on the best distance previously recorded for this slot.
[CommandListOverrideMatchingTexture]
local $hamming_distance = $PoolHammingDistances[$slot_id]
if $hamming_distance == $best_hamming_distance
    ; Prevents less accurate match from replacing a better match already assigned to this slot.
    if $hamming_distance < $PoolInitialTextures[$slot_id]
        $PoolInitialTextures[$slot_id] = $hamming_distance
        ps-t[$slot_id] = ref ResourceTexture
    endif
endif
```

The hashes and the format are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* **Iteration.** `ps->srv_first_slot` and `ps->srv_last_slot` give the first and the last texture slot that the current pixel shader uses. `[CommandListIterateTextureSlots]` walks the slots between them with a recursive command list, and `ps->srv_type($slot_id)` skips the slots that the shader does not use.
* **Callback.** The loop runs `CommandListCallback_OnTextureSlot` for each slot. Before each loop, a `ref` assignment points the callback at the work to do, so one loop serves the snapshot, both matching passes and the restore. See [Proxy command lists](../command-lists/README.md#proxy-command-lists).
* **Snapshot.** `PoolInitialTextures` keeps a reference to the game's texture of each slot. The dHash is read from these textures, so a slot that already holds a replacement is still compared by its original texture.
* **Pass 1.** `->HammingDistance(FilterTexture)` counts the bits that differ between the dHash of the texture and `match_dhash`. `0` is an identical hash, and `64` shares no bits. The pass saves the distance of each slot and the smallest distance of all slots. An error is a negative number, so the script turns it into `65`, which never matches.
* **Pass 2.** The texture is replaced only in the slots whose distance equals the smallest one, and only when that distance is within the threshold. The threshold comes from `match_confidence`: `0.75` allows 16 different bits.
* **Restore.** `post Run = CommandListRestoreInitialTextures` binds the saved textures after the draw.

With `$use_dll_strategy = 1`, the line `ps-t[FilterTexture] = ref ResourceTexture` does both passes in the DLL.

## Adapting it

* Raise `match_confidence` to accept only closer matches, and lower it to accept more variants.
* To replace several textures, add a filter and a resource for each one. Also copy `[CommandListOverrideBestMatchingTexture]`, `[CommandListCalculateHammingDistance]` and `[CommandListOverrideMatchingTexture]` for each, and use the new names in the copies. Run all copies between the snapshot and the restore. The best distance recorded for a slot keeps a worse match from replacing a better one. The format check reads the slot itself, so give the replacement files the same format as the game's textures.
* Compare other metadata, such as `ps-t[$slot_id]->Width`, in `[CommandListCalculateHammingDistance]` to narrow the match.

## Related reference

* [Texture filtering](../filters/texture-filtering.md)
* [Filter declaration](../filters/filter-declaration.md)
* [Slot indexing](../resources/slot-indexing.md)
