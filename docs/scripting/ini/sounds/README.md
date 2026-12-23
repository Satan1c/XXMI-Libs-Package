# Sounds

**XXMI DLL** can play sound from an INI, through [DirectXTK](https://github.com/microsoft/DirectXTK)'s XAudio2 wrapper.

Nothing is created until an INI declares a sound: a mod that makes no sound opens no audio device, mixes nothing and starts no thread.

## Declaring a Sound

A sound is declared in a section whose name begins with `Sound`:

```ini
[SoundClick]
filename = click.wav
volume = 0.8
overlap = true
```

| Key | Default | Meaning |
| --- | --- | --- |
| `filename` | - | The audio file to play, see [File Formats](#file-formats). Resolved beside the DLL, or inside the namespace of the INI that declared it, exactly as `[Resource*]` filenames are. A section without it logs a warning and is not declared, so `Play`, `Stop` and the properties on it report an unknown sound. |
| `volume` | `1.0` | A multiplier on the file's own level. |
| `speed` | `1.0` | A multiplier on the file's own rate, from `0.5` to `2.0`. |
| `loop` | `false` | Whether playback repeats until stopped. |
| `overlap` | `false` | Whether each play starts a voice of its own. See [Overlap](#overlap). |

The audio device is opened and the files are read and decoded while the INI is read, so neither happens inside a frame. A file that is missing or cannot be loaded shows a notice on the overlay. A missing audio device is only logged at the info level. In both cases the sound is silent and the mod keeps working.

An out-of-range `volume` or `speed` is clamped to its range with a warning. A value that is not a number falls back to the default.

`speed` resamples a single buffer on a single voice, so it shifts the pitch as much as it changes the tempo. XAudio2 creates its voices with a maximum frequency ratio of two, which is where the range comes from.

## File Formats

The extension of the file, in any case, chooses what reads it:

| Extension | Read by | Needs |
| --- | --- | --- |
| `.wav` | DirectXTK | PCM, IEEE float or MS ADPCM data. |
| `.mp3` | A decoder inside the DLL | Nothing. |
| `.aac`, `.m4a`, `.wma` | Windows Media Foundation | A codec for the file in Windows. Windows N editions have none until the Media Feature Pack is installed. |

Any other extension is read as a `.wav`. An MP3 or Ogg renamed to `.wav` is the usual mistake and is rejected with a reason on the overlay. Give an MP3 its own extension back, and convert an Ogg first:

```
ffmpeg -i music.ogg -c:a pcm_s16le music.wav
```

The whole file is held in RAM. All formats but `.wav` are held decoded, so one minute of 44.1 kHz 16-bit stereo takes about 10 MB however small the file is. A file that decodes to more than 2 GB is rejected.

The overlay notice names the file and the reason: it cannot be read, it holds no audio of its format, its sample rate or channel count changes part way, Media Foundation is missing, or Windows has no codec for it. The sound is then silent until the next reload of the INI. An MP3 that is damaged or cut short part way still loads, and plays what could be decoded, unless the damage changes a frame's sample rate or channel count.

## Overlap

A `[Sound*]` is played in one of two ways, and `overlap` chooses which:

**`overlap = false`** - the section owns one voice for the life of the process. Each `Play` restarts that voice, cutting off whatever it was already playing, and because the voice is the DLL's own it can be stopped, started part way in, and asked where it is. This is what a music track wants.

**`overlap = true`** - each `Play` takes a voice from the engine, which recycles it once the sound ends. Several plays sound at once, so hits in quick succession pile up rather than cutting each other off. Nothing holds those voices afterwards, so such a sound cannot be stopped, cannot be started part way in, and has no single position to report. `Playing` still answers, from the engine's count of the plays of that file still sounding. This is what a click or a hit wants.

Each sounding voice costs a resample and a mix on the audio thread, so hundreds of overlapping plays are a CPU cost like any other. There is no count at which a play is refused.

## Playing and Stopping

```ini
[SoundMap]
filename = map.wav

[KeyPlay]
key = p
Run = CommandListPlay

[CommandListPlay]
Play = SoundMap
```

`Play` optionally takes a second argument, an expression giving where in the sound to begin, in milliseconds:

```ini
; Half a second in
Play = SoundMap, 500
Play = SoundMap, $resume_at
```

An offset is only meaningful for a sound that owns its voice; giving one to an overlapping sound is a warning and is ignored. One that is negative or past the end of the sound is logged and plays from the start.

With `loop`, an offset only applies to the first pass. The passes after it repeat the loop region of the file's `smpl` chunk, or the whole sound if the file has none or the offset is past it.

`Stop` stops a sound that owns its voice, and does nothing to one that overlaps:

```ini
Stop = SoundMap
```

Both commands work wherever a command list runs. `[Key]` and `[Preset]` sections do not take them: run a command list that holds them with `Run = CommandList...`.

## Properties

A declared sound answers for its own state through `->`, which makes it a clock to place anything else against:

| Property | Meaning |
| --- | --- |
| `Position` | How far into the sound playback is, in milliseconds, counted from the samples XAudio2 has played rather than from frames. Includes the offset it was started at. |
| `Length` | The length of the file, in milliseconds. |
| `Playing` | `1` while the sound is playing, `0` otherwise. |
| `Speed` | The `speed` the section was declared with. |
| `Volume` | The `volume` the section was declared with. |

```ini
[CommandListBeat]
local $beat = SoundMap->Position / 500
if SoundMap->Playing && SoundMap->Position > SoundMap->Length - 2000
    ; Two seconds left
endif
```

`Position` only answers for a sound that owns its voice, since an overlapping one may have several plays sounding at different points; it reports `0`. `Playing` answers for both, but for an overlapping sound it counts every play of that **file**, so two sections naming one file answer for each other.

A looping sound's `Position` is not wrapped by its length: it keeps counting up through each pass, so it can exceed `Length`. Use a modulo to find the place within the current pass.

The position is in the sound's own time, so `speed` does not change what `Position` and `Length` mean.
