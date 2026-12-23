# Slot Range Capture

A mod shares its shaders with the rest of the game. A texture slot that the mod overrides for one draw call stays overridden for later draws that use the same shader, unless the mod restores the game's textures. This example captures a range of pixel shader slots into a pool before the override and restores them after the draw. Slot ranges make each direction one operation, whatever the slot count.

```ini
[PoolCapturedSlots]
; One element per captured slot: ps-t3, ps-t4 and ps-t5.
pool_size = 3

[TextureOverrideCharacter]
hash = 12345678

; Capture: the pool elements point at the game's textures, no data is copied.
PoolCapturedSlots[0:2] = ref ps-t[3:5]

ps-t3 = ref ResourceDiffuse
ps-t4 = ref ResourceNormalMap
ps-t5 = ref ResourceLightMap

; Release after the draw: the slots get the captured references back.
post ps-t[3:5] = ref PoolCapturedSlots[0:2]
```

## How it works

* `[PoolCapturedSlots]` declares a pool with three elements, one for each slot in `ps-t[3:5]`.
* `PoolCapturedSlots[0:2] = ref ps-t[3:5]` copies the references of the three bound slots into the pool. `ref` stores the reference only, so the textures are not copied.
* The mod then binds its own textures to `ps-t3` to `ps-t5`.
* `post ps-t[3:5] = ref PoolCapturedSlots[0:2]` runs after the draw and binds the captured references back to the same slots.
* Both ranges have three elements, so the two sides only need the same size. The pool holds the overridden slots, not a copy of the slot numbers.

Slot ranges are written with `[first:last]`, where both ends are included. See [Slot indexing](../resources/slot-indexing.md#slot-ranges) and [Copy options](../resources/slot-indexing.md#copy-options). With options such as `copy` or `raw`, each slot is copied on its own.

## Adapting it

* Change the range and `pool_size` together to capture other slots. Both sides must have the same number of elements.
* When the capture and the release sit in different command lists, put each line in its own `[CommandList...]` section. Guard the capture with a global flag, so a second draw does not capture the mod's own textures.

## Related reference

* [Slot indexing](../resources/slot-indexing.md)
* [Pool variables](../pools/variables.md)
