# Play Sounds

This guide plays a WAV file when a key is pressed and stops it on a second key.

## What you will build

A sound declared with `[SoundRain]`, a key that plays it, and a key that stops it.

## What you need

- The mod from [Getting Started](getting-started.md).
- A WAV or MP3 file. The guide uses `rain.wav`.

## Steps

### 1. Declare the sound

Put `rain.wav` in `Mods/MyFirstMod/sounds/` and add the section:

```ini
[SoundRain]
filename = sounds\rain.wav
volume = 0.5
loop = true
```

- `filename` is looked up next to the `.ini` file.
- `volume` sets the volume. The default is `1.0`.
- `loop = true` repeats the sound until it is stopped. The default is `false`. `1` and `0` also work. It is ignored with `overlap = true`.

A command can set the volume while the sound plays, for example `SoundRain->Volume = 0.5`. A config reload brings back the value in the section.

See [sound sections](../scripting/ini/sounds/README.md) for the other keys and file types.

### 2. Add the Play and Stop keys

A key section cannot hold `Play` or `Stop` directly, so it runs a command list:

```ini
[KeyPlayRain]
Key = p
Run = CommandListPlayRain

[KeyStopRain]
Key = o
Run = CommandListStopRain

[CommandListPlayRain]
Play = SoundRain

[CommandListStopRain]
Stop = SoundRain
```

- `Play = SoundRain` starts the sound.
- `Stop = SoundRain` stops it.

The complete INI for this guide:

```ini
[SoundRain]
filename = sounds\rain.wav
volume = 0.5
loop = true

[KeyPlayRain]
Key = p
Run = CommandListPlayRain

[KeyStopRain]
Key = o
Run = CommandListStopRain

[CommandListPlayRain]
Play = SoundRain

[CommandListStopRain]
Stop = SoundRain
```

### 3. Check the result

Start the game with `log_level = info`. Press P. The sound should play and repeat.
Press O. The sound should stop.
If the file is missing or cannot be read, the log shows a warning.

## Common mistakes

- **No sound.** The path in `filename` is wrong, or the contents of the file do not match its extension.
- **The key does nothing.** `Play` or `Stop` is written directly in the key section. Use `Run` with a command list.
- **The sound does not stop.** `Stop` names a different section, or the sound was started with `overlap = true`.

## Reference

- [Sound sections](../scripting/ini/sounds/README.md)
- [Sound command](../scripting/ini/commands/sound.md)
- [Key bindings](../common/key-bindings.md)
