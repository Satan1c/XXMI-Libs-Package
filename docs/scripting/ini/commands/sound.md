# Sound Commands

```ini
Play = SoundFoo
Play = SoundFoo, 500
Play = SoundFoo, -1800
Stop = SoundFoo
```

- `Play` starts the named sound. The optional second argument is a start offset in milliseconds.
- A negative offset on a sound with `stream = true` plays that much silence first, up to 30 seconds, and the sound starts at `Position` `0`. Any other sound that owns its voice logs a line and plays from the start.
- `Stop` stops the named sound.
- An unknown sound name produces a warning.
- A warning is logged when a sound with a start offset overlaps, since an overlapping sound cannot start part way in.
- `Stop` does nothing for an overlapping sound, since each of its plays belongs to the engine.

`Play` and `Stop` go to both lists by default.

Sound properties are read with `SoundFoo->` in expressions: `Position`, `Length`, `Playing`, `Status`, `Speed` and `Volume`. See [sounds](../sounds/README.md) for the sound sections.
