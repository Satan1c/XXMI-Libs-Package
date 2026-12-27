# Pools

Pools provide indexed storage for INI scripting entities.

A pool manages a fixed number of elements (a [filter pool](filter-pools.md) has no limit) that can be accessed using different indexing strategies. Every element can store a resource, an INI variable or a sound, or [several of them](declaration.md#element-types).

## When to Use

Use a pool when a command list needs one resource, variable or sound per object, element or texture, instead of a single global. The index type sets how an element is found: `ring` and `static` take an element number, `fifo` and `spatial` take a key or position, and `filter` picks an entry by filter.

A single resource or variable needs no pool.

## Topics

- [Declaration](declaration.md) - all `pool_` options: size, index type, initialization, expiration, element types and variable defaults
- [Indexing](indexing.md) - Ring, Static, FIFO and Spatial indexing
- [Pool Metadata](pool-metadata.md) - pool and element identity, indices, size, etc
- [Pool Operations](pool-operations.md) - pool references (proxies), descriptor copies and resets
- [Filter Pools](filter-pools.md) - store resources and variables under filters and read the matching one with `Pool->Match(x)` or `$Pool->Match(x)`
- [Resources](resources.md) - pool resource templates, access, assignment, ranges and usage
- [Variables](variables.md) - pool variable access, assignment, full range operations and persistence
- [Sounds](sounds.md) - storing sounds in elements, playing and controlling them by index
- [Threads](threads.md) - what is safe to do from several threads, and what is not

## Examples

- [Pool-Based Tracker](../examples/pool-based-tracker.md) - keep resource results from the last N frames using a Ring pool
- [Sound Pool](../examples/sound-pool.md) - play the song that a variable picks, after a lead-in
- [Per-Object State](../examples/per-object-state.md) - track per-object variables and resources with a FIFO pool and expiration