# Sound Commands

```ini
Play = SoundFoo
Play = SoundFoo, 500
Play = SoundFoo, -1800
Stop = SoundFoo
```

- `Play` starts the named sound. The optional second argument is a start offset in milliseconds.
- A negative offset on a sound with `stream = true` plays that much silence first, up to 30 seconds, and the sound starts at `Position` `0`. Any other sound that owns its voice logs a line and plays from the start. An offset past the end of the sound also plays from the start.
- `Stop` stops the named sound.
- An unknown sound name produces a warning.
- A warning is logged when a sound with a start offset overlaps, since an overlapping sound cannot start part way in.
- `Stop` does nothing for an overlapping sound, since each of its plays belongs to the engine.

`Play` and `Stop` go to the pre list by default, so they run once. For a sound when a key is released or a toggle goes off, write `post Play`.

Sound properties are read with `SoundFoo->` in expressions: `Position`, `Length`, `Playing`, `Status`, `Speed` and `Volume`. `Speed` and `Volume` can also be set, for example `SoundFoo->Volume = 0.5` or `SoundFoo->Volume += 0.1`. A playing sound changes at once, unless it has `overlap = true`. A config reload brings back the values of the section.

See [sounds](../sounds/README.md) for the sound sections.
