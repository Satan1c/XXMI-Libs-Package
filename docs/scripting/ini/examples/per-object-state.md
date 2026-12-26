# Per-Object State

The game draws many instances of the same mesh. This example keeps the previous frame's transform of each instance, so a compute shader can calculate motion vectors from the two transforms. The number of instances is not known in advance.

A `fifo` pool tracks each instance by a key. The key here is the identity of the per-object constant buffer, `@vs-cb1`. This assumes that the game keeps one buffer per instance. Each pool element stores two things: the buffer from the previous frame as its resource, and the frame it was saved in as its variable.

```ini
[Constants]
global $object_id = 0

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

[ShaderOverrideObject]
; Placeholder: the hash of the shader that draws the object.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideObject]
; Placeholder: the hash of the object's index buffer.
hash = 12345678
; Key for this instance: the identity of its constant buffer.
$object_id = @vs-cb1

if $PoolObjects[$object_id] == FRAME_NUMBER
    ; Second draw of this instance in the same frame: skip the motion vector pass.
elif $PoolObjects[$object_id] == FRAME_NUMBER - 1
    ; Drawn last frame, so the previous transform is available.
    cs-cb1 = ref PoolObjects[$object_id]
    Run = CommandListMotionVectors
    cs-cb1 = null
endif

; Save the current transform for the next frame.
PoolObjects[$object_id] = copy vs-cb1
$PoolObjects[$object_id] = FRAME_NUMBER

[CommandListMotionVectors]
; cs-cb0 is the current transform, cs-cb1 is the previous one.
cs-cb0 = ref vs-cb1
Run = CustomShaderMotionVectors
cs-cb0 = null

[CustomShaderMotionVectors]
cs = motion_vectors.hlsl
cs-u0 = ref ResourceMotionVectors
Dispatch = 1, 1, 1
cs-u0 = null

[ResourceMotionVectors]
type = RWBuffer
format = R32G32B32A32_FLOAT
array = 64

[KeyReset]
key = F5
Run = CommandListReset

[CommandListReset]
; Set all saved buffers to null.
PoolObjects[*] = null
; Set every variable to the default value, -1.
$PoolObjects[*] = null
```

The hashes are placeholders. Replace them with the hashes from your own frame analysis. `motion_vectors.hlsl` stands for your own compute shader, and the `Dispatch` line and `[ResourceMotionVectors]` have to fit it.

## How it works

* `[ShaderOverrideObject]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideObject]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* [`@vs-cb1`](../resources/resource-metadata.md#resource-identity-) is a number that identifies the buffer bound to `vs-cb1`. It stays the same while the game keeps using that buffer for the instance.
* `pool_index_type = fifo` gives each `$object_id` its own element. When all 32 elements are taken, a new instance takes the element of the instance that was added first. The element keeps the old resource and variable until each is assigned, so assign both together, as the last two lines of `[TextureOverrideObject]` do.
* `pool_variable_default_value = -1` makes `$PoolObjects[$object_id]` return `-1` for an instance that is not tracked. The `if` and the `elif` both fail, and the instance is only recorded.
* `pool_element_type_switch_reset = 0` lets the resource and the variable of an element be assigned separately. With the default of `1`, the `$PoolObjects[...]` assignment would clear the resource that was copied just before.
* `pool_expiration_timeout_frames = 1` expires an element that was not assigned for more than one frame. Its key is forgotten, its resource becomes `null` and its variable becomes `-1`. A stale transform is therefore never paired with a new instance that reuses the key.
* `$PoolObjects[$object_id] = FRAME_NUMBER` stores the frame of the last draw. The `elif` branch checks that the instance was drawn in the previous frame.
* `[KeyReset]` clears every element. `PoolObjects[*] = null` clears the saved resources, and `$PoolObjects[*] = null` marks every element as not seen.

Because the timeout is 1 frame, a tracked instance was always updated in the previous frame. The explicit `FRAME_NUMBER - 1` check keeps the logic correct when the timeout is raised, for example for an instance that is culled for a frame.

## Adapting it

* If the game packs all instances into one buffer, `@vs-cb1` is the same for all of them. Use `vs-cb1->Offset` as the key instead, if each instance keeps its window from frame to frame. The `copy` and `ref` lines stay the same, because both take only the window that the game bound.
* Raise `pool_expiration_timeout_frames` to keep an instance through short gaps, such as culled frames.
* Raise `pool_size` above the number of instances that are visible at the same time.

## Related reference

* [Pool declaration](../pools/declaration.md)
* [Pool variables](../pools/variables.md)
* [Resource metadata](../resources/resource-metadata.md)
