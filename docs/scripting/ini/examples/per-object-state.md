# Per-Object State

The game draws many instances of the same mesh. This example keeps the previous frame's transform of each instance, so a motion vector shader can compare the two transforms. The number of instances is not known in advance, so the pool evicts the oldest instance when it is full.

```ini
[PoolObjects]
; Keep up to 32 instances.
pool_size = 32
pool_index_type = fifo
; Each element keeps both a resource and a variable.
pool_element_type_switch_reset = 0
; Forget an instance that was not drawn for more than 1 frame.
pool_expiration_timeout_frames = 1
; -1 marks an instance that was not seen yet.
pool_variable_default_value = -1

[TextureOverrideObject]
hash = 12345678
; Key for this instance. The offset is only unique if the game gives each object its own window.
$object_id = vs-cb1->Offset

if $PoolObjects[$object_id] == FRAME_NUMBER
    ; Second draw of this instance in the same frame. The previous transform is already saved.
elif $PoolObjects[$object_id] == FRAME_NUMBER - 1
    ; Drawn last frame, so the previous transform is available.
    cs-cb1 = ref PoolObjects[$object_id]
    Run = CommandListMotionVectors
endif

; Save the current transform for the next frame.
PoolObjects[$object_id] = copy vs-cb1
$PoolObjects[$object_id] = FRAME_NUMBER

[KeyReset]
key = F9
Run = CommandListReset

[CommandListReset]
PoolObjects[*] = null
$PoolObjects[*] = null
```

The hash is a placeholder. Replace it with the hash of your object's shader or texture.

## How it works

* `pool_index_type = fifo` gives each `$object_id` its own element. When all 32 elements are taken, a new instance evicts the oldest one.
* `pool_variable_default_value = -1` makes `$PoolObjects[$object_id]` return `-1` for an instance that is not tracked, so the first `if` and `elif` both fail and the instance is recorded.
* `pool_element_type_switch_reset = 0` lets the resource and the variable of an element be assigned separately. With the default of `1`, the `$PoolObjects[...]` assignment would clear the resource that was copied just before.
* `pool_expiration_timeout_frames = 1` expires an element that was not assigned for more than one frame. A key that is no longer drawn is forgotten, so a stale transform is never paired with a new instance that reuses the key.
* `$PoolObjects[$object_id] = FRAME_NUMBER` stores the frame of the last draw. The `elif` branch checks that the instance was drawn in the previous frame.
* `[KeyReset]` clears every element. `PoolObjects[*] = null` clears the saved resources, and `$PoolObjects[*] = null` marks every element as not seen.

Because the timeout is 1 frame, a tracked instance was always updated in the previous frame. The explicit `FRAME_NUMBER - 1` check keeps the logic correct when the timeout is raised, for example for an instance that is culled for a frame.

## Adapting it

* Replace `vs-cb1->Offset` with any value that identifies the object, such as a value the game writes into a constant buffer.
* Raise `pool_expiration_timeout_frames` to keep an instance through short gaps, such as culled frames.

## Related reference

* [Pool declaration](../pools/declaration.md)
* [Pool variables](../pools/variables.md)
* [Resource metadata](../resources/resource-metadata.md)
