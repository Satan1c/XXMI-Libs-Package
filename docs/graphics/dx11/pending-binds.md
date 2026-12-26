# Pending Binds

Shader resource (`t`) and constant buffer (`cb`) binds made by INI commands are recorded and sent to Direct3D 11 together, before anything that could read them, so only the last bind of each slot is applied. Scripts need no change and no INI key controls this: draws, slot reads and `CheckTextureOverride` see the same bindings as if each bind were sent at once.

## Effect on a command list

Binding the same slot twice in one run sends only the second bind to Direct3D 11:

```ini
[ResourceFirst]
filename = First.dds

[ResourceSecond]
filename = Second.dds

[CommandListBindTwice]
ps-t0 = ref ResourceFirst
ps-t0 = ref ResourceSecond
```

`ResourceFirst` is never bound to the device. A draw, a slot read or `CheckTextureOverride` after the run sees `ResourceSecond`.

A shader resource bind that equals what the slot already holds is not sent. During a draw, the binds of all `[ShaderOverride]` lists are sent once, before the draw.

## Settings

There is no INI key for pending binds, and no log line is written for them.
