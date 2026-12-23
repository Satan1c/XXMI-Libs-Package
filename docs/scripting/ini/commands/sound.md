# Sound Commands

```ini
play = SoundFoo
play = SoundFoo, 500
stop = SoundFoo
```

- `play` starts the named sound. The optional second argument is a start offset in milliseconds.
- `stop` stops the named sound.
- An unknown sound name produces a warning.
- A warning is logged when a sound with a start offset overlaps, since an overlapping sound cannot start part way in.
- `stop` does nothing for an overlapping sound, since each of its plays belongs to the engine.

`play` and `stop` go to both lists by default.

Sound properties are read with `SoundFoo->` in expressions: `position`, `length`, `playing`, `speed` and `volume`. See [sounds](../sounds/README.md) for the sound sections.
