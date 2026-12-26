# Slot Range Capture

A mod shares its shaders with the rest of the game. A texture slot that the mod overrides for one draw call stays overridden for later draws, unless the mod restores the game's textures. The usual fix captures the slots before the override and restores them after the draw, with one line per slot: [ZZMI's SlotFix](https://github.com/leotorrez/ZZMI-Package/tree/main/ZZMI/Core/ZZMI/Libraries/SlotFix) uses 38 lines to capture and restore `ps-t0` to `ps-t18`. With [slot ranges](../resources/slot-indexing.md#slot-ranges) each direction is one line and one operation, whatever the slot count.

```ini
[PoolCapturedSlots]
; One element per captured slot: ps-t3, ps-t4 and ps-t5.
pool_size = 3

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678

; Capture: the pool elements point at the game's textures, no data is copied.
PoolCapturedSlots[0:2] = ref ps-t[3:5]

ps-t3 = ref ResourceDiffuse
ps-t4 = ref ResourceNormalMap
ps-t5 = ref ResourceLightMap

; Release after the draw: the slots get the captured textures back.
post ps-t[3:5] = ref PoolCapturedSlots[0:2]

[ResourceDiffuse]
filename = diffuse.dds

[ResourceNormalMap]
filename = normal_map.dds

[ResourceLightMap]
filename = light_map.dds
```

The hashes and the slots are placeholders. Replace them with the values from your own frame analysis.

## How it works

* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `PoolCapturedSlots[0:2] = ref ps-t[3:5]` reads the three slots in one step, with at most one `PSGetShaderResources` call. `ref` stores references only, so the textures are not copied.
* `post ps-t[3:5] = ref PoolCapturedSlots[0:2]` runs after the draw and binds the captured textures with one `PSSetShaderResources` call. It creates no views, because an element captured from a slot already holds a view of the right type.
* Both ends of a range are included. The two sides state their own bounds and only have to match in size, so the pool holds just the overridden slots.
* The release must not use `unless_null`. A slot that the game left empty is captured as an empty element, and restoring that element has to unbind the slot. With `unless_null` the mod's texture would stay bound.

`ref` is the fast path for ranges. With `copy` or other options such as `raw`, each slot goes through a separate single-slot copy, and only the one call that reads or binds the slots is shared. See [Copy options](../resources/slot-indexing.md#copy-options).

## Capturing Once for Many Draws

The capture and the release can sit in different command lists, for example when a mod framework restores the slots at the end of the frame. The capture then needs a guard. Without it, a second draw would capture the mod's own textures over the game's:

```ini
[Constants]
global $captured = 0

[PoolCapturedSlots]
pool_size = 3

[CommandListCaptureSlots]
if !$captured
    PoolCapturedSlots[0:2] = ref ps-t[3:5]
    $captured = 1
endif

[CommandListReleaseSlots]
if $captured
    ps-t[3:5] = ref PoolCapturedSlots[0:2]
    PoolCapturedSlots[*] = null
    $captured = 0
endif
```

* Run `CommandListCaptureSlots` before the first override, and `CommandListReleaseSlots` once after the last draw that needs the mod's textures.
* `PoolCapturedSlots[*] = null` marks every element as empty, so a later read of the pool returns `null` and not an old texture. Each element keeps its reference to the texture until the next capture replaces it.

## Adapting it

* Change the range and `pool_size` together to capture other slots.
* Use the same lines for unordered access views and constant buffers, for example `cs-u[0:1]` or `vs-cb[0:3]`.

## Related reference

* [Slot indexing](../resources/slot-indexing.md)
* [Pool resources](../pools/resources.md#pool-resource-ranges)
