# Pool-Based Tracker

This example keeps the `cs-u0` result of each frame in a two-element pool, so a compute shader can read the results of the last two frames. The game processes all objects in one batch, and the pool keeps the results of the previous frame next to the current one.

```ini
[PoolHistory]
pool_size = 2

[ShaderOverrideShapeKeyCS]
; Replace with the hash of the compute shader.
hash = 0123456789abcdef
allow_duplicate_hash = true
CheckTextureOverride = cs-u0

[TextureOverrideCSU0]
; Replace with the hash of the object's cs-u0 resource.
hash = 12345678
post PoolHistory[FRAME_NUMBER] = copy cs-u0
```

The hashes above are placeholders. Replace them with the hashes from your own frame analysis.

## How it works

* `[PoolHistory]` declares a pool with two elements. `pool_size` is the only key needed, because the default index type is `ring`.
* `[ShaderOverrideShapeKeyCS]` runs its `CheckTextureOverride` line each time the compute shader is dispatched, so `cs-u0` is checked on those draws. `allow_duplicate_hash` lets more than one shader section share the hash.
* `[TextureOverrideCSU0]` matches the `cs-u0` resource. Its `post` line copies the resource after the draw.
* `PoolHistory[FRAME_NUMBER]` uses the frame number as the pool index. The ring index wraps around the pool size, so frame 0 and frame 2 both write element 0, and frame 1 and frame 3 both write element 1.

Writing frame 2 overwrites element 0, so the pool always holds the results of the two most recent frames.

## Adapting it

* Bind the two elements to a custom compute shader with `cs-t0 = ref PoolHistory[0]` and `cs-t1 = ref PoolHistory[1]`, or with `PoolHistory[FRAME_NUMBER]` and the element before it.
* Raise `pool_size` to keep more frames. Each element holds one copy of the resource.

## Related reference

* [Pool declaration](../pools/declaration.md)
* [Pool indexing](../pools/indexing.md)
* [Texture override sections](../sections/texture-override.md)
