# Threads

A game can record draw and dispatch calls on deferred contexts from several threads. A command list triggered by such a call runs on the recording thread when the call is recorded, not at `ExecuteCommandList`. All threads share the same pools and pool variables.

## Guaranteed

Each pool has a lock that covers its element table and index. On every thread:

- Looking up an element, allocating a `fifo` or `spatial` key, evicting, expiring and switching the element type happen under the lock.
- Two threads that initialize the same element at the same time initialize it once. The second thread does not reset a value the first one assigned.
- `PoolFoo[*] = null` and `$PoolFoo[*] = null` each reset the elements in one locked step.
- A filter pool has its own lock, which covers storing and removing entries. Reading an entry and `->Match` take no lock, except when the match index is rebuilt after a filter changed.
- `PoolFoo = copy_desc PoolBar` replaces the index settings of `PoolFoo` and resizes it to the size of `PoolBar` in one locked step. Elements that remain keep their resources. With `pool_lazy_initialization = 0` in `PoolBar`, their variables are reset. If `PoolBar` is smaller, the elements past the new size are hidden, not destroyed: no runtime index reaches them (a literal index of a `static` pool, resolved at parse time, still does), and neither `PoolFoo = null` nor `PoolFoo[*] = null` resets them. A later `copy_desc` that grows the pool brings them back with their resources and variable values, or with reset variables if `pool_lazy_initialization = 0`.

## Not Guaranteed

Variable values are read and written outside the pool lock:

- `$PoolFoo[$i] = $PoolFoo[$i] + 1` is not atomic. Two threads that run it at the same time can lose an increment.
- Apart from `[*] = null`, a range operation runs one element at a time, so another thread can see a range that is only partly updated.
