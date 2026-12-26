# Pool-Based Tracker

This example keeps the `cs-u0` result of the last two frames in a two-element pool, so a custom compute shader can compare them. The game calculates the shape keys of all objects in one batch, and the pool follows one of these objects.

```ini
[PoolHistory]
pool_size = 2
; Each element is copied at most once per frame.
max_copies_per_frame = 1

[ShaderOverrideShapeKeyCS]
; Placeholder: the hash of the shape key compute shader.
hash = 0123456789abcdef
allow_duplicate_hash = true
CheckTextureOverride = cs-u0

[TextureOverrideCSU0]
; Placeholder: the hash of the object's cs-u0 resource.
hash = 12345678
post PoolHistory[FRAME_NUMBER] = copy cs-u0
```

The hashes are placeholders. Replace them with the hashes from your own frame analysis.

## How it works

* `[PoolHistory]` declares a pool with two elements. The default index type is `ring`, so an index past the end wraps around.
* `[ShaderOverrideShapeKeyCS]` runs its `CheckTextureOverride` line on each dispatch of the compute shader, so each dispatch checks the resource in `cs-u0`. `allow_duplicate_hash = true` silences the duplicate hash warning, if every section with this hash sets it.
* `[TextureOverrideCSU0]` matches the `cs-u0` resource. Its `post` line copies the resource after the dispatch, when the results are ready.
* `max_copies_per_frame = 1` limits each pool element to one copy per frame. When the shader is dispatched more than once for the object in a frame, only the first dispatch is copied. The limit saves the cost of repeated copies.

`PoolHistory[FRAME_NUMBER]` uses the frame number as the pool index:

```text
Frame 0 -> PoolHistory[0]
Frame 1 -> PoolHistory[1]
Frame 2 -> PoolHistory[0]
Frame 3 -> PoolHistory[1]
```

Frame 2 overwrites element 0, so the pool always holds the results of the two most recent frames.

## Adapting it

* Bind both elements to a custom compute shader, for example to calculate a motion vector for each vertex. `cs-t0 = ref PoolHistory[FRAME_NUMBER]` is the current frame and `cs-t1 = ref PoolHistory[FRAME_NUMBER - 1]` is the previous one. Set both slots to `null` after the pass.
* Raise `pool_size` to keep more frames. Each element holds one copy of the resource.
* Remove `max_copies_per_frame` if later dispatches in the frame change the result again and you need the final one.

## Related reference

* [Pool declaration](../pools/declaration.md)
* [Pool indexing](../pools/indexing.md)
* [Resource options](../resources/resource-options.md#max_copies_per_frame)
* [Texture override sections](../sections/texture-override.md)
