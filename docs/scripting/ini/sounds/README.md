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
| `filename` | - | The audio file to play, see [File Formats](#file-formats). Looked up in the folder of the INI that declared it, then in the DLL folder, as `[Resource*]` filenames are. A section without it logs a warning and is not declared, so `Play`, `Stop` and the properties on it report an unknown sound. |
| `volume` | `1.0` | A multiplier on the file's own level, from `0` to `16777216`. Values above `1.0` amplify and can clip. |
| `speed` | `1.0` | A multiplier on the file's own rate, from `0.5` to `2.0`. |
| `loop` | `false` | Whether playback repeats until stopped. Ignored with `overlap = true`, with a warning. |
| `overlap` | `false` | Whether each play starts a voice of its own. See [Overlap](#overlap). Ignored, with a warning, when `stream` is `true`. |
| `stream` | `false` | Whether the file is read from disk in pieces instead of kept decoded in RAM. MP3 and some WAV files only. See [Streaming](#streaming). |

The audio device is opened while the INI is read, and [Loading](#loading) says when the files are read. A file that is missing or cannot be loaded shows a notice on the overlay. A missing audio device is only logged at the info level, and the DLL looks for one again once a second. If the audio engine itself cannot start, it is tried again only at a config reload. In all these cases the sound is silent and the mod keeps working.

When the audio device is lost, all sounds stop. The DLL opens a device again at once, or looks for one once a second while there is none, and the files stay loaded. A sound does not resume by itself: use `Play` again. Without a device, `Play` on a sound that owns its voice sets `Status` to `4`.

An out-of-range `volume` or `speed` is clamped to its range with a warning. A value that is not a number falls back to the default.

`speed` resamples a single buffer on a single voice, so it shifts the pitch as much as it changes the tempo. XAudio2 creates its voices with a maximum frequency ratio of two, which is where the range comes from.

## Loading

Reading and decoding a file never happens inside a frame. When it happens depends on how the sound is used:

| Sound | At config load | At `Play` |
| --- | --- | --- |
| Named by a line, as in `Play = SoundFoo`, `Stop = SoundFoo` or `SoundFoo->Volume` | Read and decoded. | Starts at once. |
| Not named by such a line, for example only stored in a [pool](../pools/sounds.md) | The file and its header are checked. | The first `Play` decodes the file on a worker thread and starts the sound when it is ready. It then stays loaded until the next reload of the INI. |
| `stream = true` | The header is read. | A worker thread reads the file in pieces, see [Streaming](#streaming). |

While the first `Play` waits for the file, `Status` is `1`, `Length` is `0`, `Position` stays at the start offset of the play, and `Volume` and `Speed` can be set. `Stop` cancels the waiting play. Another `Play` replaces it, also with `overlap = true`, so one play starts when the file is ready. The file is not decoded again.

The check finds a missing file, a wrong format and a missing codec at config load. Damage further into the file is found by the first `Play`, which shows the notice once. The sound then reads `Status` `4` until the next reload.

At `log_level = info` the log has a line `Sound: SoundFoo is decoded by its first play` for each sound that waits, and a line `Sound: loaded <path>` for each file that was decoded.

## File Formats

The extension of the file, in any case, chooses what reads it:

| Extension | Read by | Needs |
| --- | --- | --- |
| `.wav` | DirectXTK | PCM (8, 16, 24 or 32 bits), 32-bit float or MS ADPCM data. |
| `.mp3` | A decoder inside the DLL | Nothing. |
| `.aac`, `.m4a`, `.wma` | Windows Media Foundation | A codec for the file in Windows. Windows N editions have none until the Media Feature Pack is installed. |

Any other extension is read as a `.wav`. An MP3 or Ogg renamed to `.wav` is the usual mistake and is rejected with a reason on the overlay. Give an MP3 its own extension back, and convert an Ogg first:

```
ffmpeg -i music.ogg -c:a pcm_s16le music.wav
```

A sound without `stream` holds the whole file in RAM. All formats but `.wav` are held decoded, so one minute of 44.1 kHz 16-bit stereo takes about 10 MB however small the file is. An MP3, AAC, M4A or WMA that decodes to more than 2 GB is rejected. An MP3 of that size can stream. A sound with `stream = true` reads its file in pieces instead, see [Streaming](#streaming).

The overlay notice names the file and the reason: it cannot be read, it holds no audio of its format, its sample rate or channel count changes part way, Media Foundation is missing, or Windows has no codec for it. The sound is then silent until the next reload of the INI. An MP3 that is damaged or cut short part way still loads, and plays what could be decoded, unless the damage changes a frame's sample rate or channel count.

## MP3 Start and End Trimming

An MP3 encoder adds delay at the start and padding at the end. The DLL removes both from every MP3 sound, streamed or not, when the checks below pass. Position 0 is then the first sample after the trim. A sample here is one time step, with one value per channel.

The rules below were measured against the output of BASS 2.4.18.3 with prescan on, the audio library that osu!lazer ships. They were not taken from BASS's documentation.

1. Find T, the byte offset of the first frame header. Skip an ID3v2 tag and any junk before it.
2. Check the first frame for the tag. The 4 bytes at offset 36 (MPEG-1 stereo), 21 (MPEG-1 mono, MPEG-2 and MPEG-2.5 stereo) or 13 (MPEG-2 and MPEG-2.5 mono) from T are `Xing` or `Info`. The same offsets apply to frames with a CRC. If they are not, nothing is trimmed. Otherwise the frame is the tag frame, and it is never played.
3. After the 4-byte ID comes the flags field, 4 bytes big endian, of which only the last byte is used. For each bit set, in this order, read the field it announces: frame count (4 bytes, not used for trimming) for 0x01, byte count (4 bytes) for 0x02, seek table (100 bytes) for 0x04, and quality (4 bytes) for 0x08. A field can run past the end of the frame, and is then read from the bytes that follow it.
4. The encoder tag follows these fields. If its first byte is 0, there is no encoder tag, and nothing is trimmed. Otherwise read the 3 bytes at its offset 21 as b0, b1 and b2:
   - delay_raw = b0 × 16 + (b1 >> 4)
   - padding_raw = (b1 & 15) × 256 + b2

   The encoder tag can run past the end of the frame too. Bytes past E (step 5) read as 0.
5. Find E, the end of the audio. Start from the file size. If the 3 bytes at size - 128 are `TAG`, subtract 128. Then, if the 32 bytes that end at E hold an APE footer, subtract the APE tag size. The footer starts with `APETAGEX`, its version (bytes 8 to 11, little endian) is 2000, and flag bits 3 to 28 (flags in bytes 20 to 23) are clear. The tag size is the number in bytes 12 to 15, plus 32 if flag bit 31 is set. It is subtracted only if it is above 0 and less than the file size without the ID3v1 tag.
6. R = E - T. R includes the tag frame.
7. Size check: if the byte count is present and not 0, and it differs from R by more than floor(R / 100), nothing is trimmed. The exception is LAME 3 before 3.98, where a byte count from R + 1 to R + 2147483647 passes. An encoder tag is from such a version if both are true:
   - Its first 5 bytes are `LAME3`. The byte at offset 5 can be anything.
   - The number in the 9 bytes from offset 6 is below 98. Read it as C's `atoi` does: skip whitespace, take an optional sign, then the decimal digits up to the first other byte. Without digits it is 0.

   So `LAME3.9`, `LAME3.92 ` and `LAME3.97b` are such versions, and `LAME3.98r`, `LAME3.100` and `LAME4.0` are not.
8. If delay_raw and padding_raw are both 0, nothing is trimmed.
9. Otherwise, delay = delay_raw + 529 and padding = max(0, padding_raw - 529).
   - Start: drop delay samples.
   - End: drop padding samples from the real end of the audio. The frame count is not used. If the end is not within 1 MiB after the frame being decoded, the end is not trimmed.

For example, with delay_raw 576 and padding_raw 1105, and a tag that passes the size check: delay is 1105 and padding is 576. The sound drops 1105 samples at the start and 576 at the end.

ffmpeg's default trimming is not identical. Among other differences, it does not trim for encoder names other than LAME, Lavf and Lavc, it trims when both values are 0, and it does not trim the end when the tag has no frame count.

## Overlap

A `[Sound*]` is played in one of two ways, and `overlap` chooses which:

**`overlap = false`** - the section owns one voice until the next reload of the INI. Each `Play` restarts that voice, cutting off whatever it was already playing, and because the voice is the DLL's own it can be stopped, started part way in, and asked where it is. This is what a music track wants.

**`overlap = true`** - each `Play` takes a voice from the engine, which recycles it once the sound ends. Each play sounds once: `loop` is ignored, with the warning `An overlapping sound plays once, so loop is ignored`. Several plays sound at once, so hits in quick succession pile up rather than cutting each other off. Nothing holds those voices afterwards, so such a sound cannot be stopped, cannot be started part way in, and has no single position to report. `Playing` still answers, from the count of the overlapping plays of that file still sounding. Setting `Volume` or `Speed` changes only plays that start later. This is what a click or a hit wants.

Each sounding voice costs a resample and a mix on the audio thread, so hundreds of overlapping plays are a CPU cost like any other. There is no count at which a play is refused.

## Streaming

`stream = true` plays the file from disk in pieces, instead of keeping it decoded in RAM. Use it for music. Short effects are better without it.

Only `.mp3` files and `.wav` files with PCM (8, 16, 24 or 32 bits) or 32-bit float data can stream. Any other file gives a warning on the overlay with the file, the section, the reason and the format to convert it to, and the sound reads `Status` 4. This includes `.aac`, `.m4a`, `.wma` and `.wav` files with MS ADPCM data. The warning shows when the INI loads, and later plays do nothing until the next reload. A file that fails later, while a play opens or reads it, gives the warning once, and further plays only log it.

`overlap` is ignored, with a warning, when `stream` is `true`, since a streamed sound has one voice.

```ini
[SoundTheme]
filename = music\theme.mp3
stream = true
loop = true
```

A streamed song starts shortly after `Play`, because a worker thread opens the file first. For a streamed sound:

- `Position` stays at the start offset until audio starts, pauses if the disk stalls, keeps rising across loops, holds its final value after the natural end, and is `0` after `Stop`.
- A start far into an MP3 takes longer, because the file is scanned up to that place first. The sound reads `Status` 1 until then, and other streamed sounds keep playing.
- `Length` comes from the file's header. An MP3 without a usable header length reads `0` until a background scan finishes. For a damaged MP3 the length can be off.

## Starting Before the Sound

A sound that owns its voice can start at a negative offset. It then plays that much silence first, and the first sample of the file plays at `Position` `0`. A rhythm game can use this to show its notes before the music starts:

```ini
; Position runs from -1800 to 0 in silence, then the song starts
Play = SoundTheme, -1800
```

- `Status` is `2` during the silence.
- The silence plays once. A loop does not repeat it.
- The offset is in the sound's own time, as `Position` is. With `speed = 1.5`, an offset of `-1800` is 1200 ms of silence.
- The silence is at most 30 seconds. A start further back logs a warning and starts at `-30000`.
- A `.wav` file with MS ADPCM data cannot start before the sound. It logs a line and plays from the start.

For a streamed sound:

- The file is opened while the silence plays, so opening it does not delay the clock. If the song is not ready when the silence ends, `Position` waits at `0` until it is.
- One worker thread serves all streamed sounds. While it is busy opening or reading another file, or scanning an MP3 for its length, the silence starts late and `Position` stays at the start offset until then.
- If the file cannot be opened or read, the silence stops, `Status` reads `4` and `Position` keeps its last value.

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

An offset is only meaningful for a sound that owns its voice; giving one to an overlapping sound is a warning and is ignored. One that is past the end of the sound is logged and plays from the start. A negative one plays silence first: see [Starting Before the Sound](#starting-before-the-sound).

With `loop`, an offset only applies to the first pass. The passes after it repeat the first forward loop in the file's `wsmp` chunk, or else its `smpl` chunk. Audio after the loop region is not played. The whole sound repeats if the file has no such loop, if the loop ends past the audio, or if the offset is at or past the end of the loop.

`Stop` stops a sound that owns its voice, and does nothing to one that overlaps, except to cancel a play that waits for the file to load:

```ini
Stop = SoundMap
```

A reload of the INI stops every sound, overlapping ones too, and resets `Position` and `Status` to `0`.

Both commands, and the properties below, also take a [pool element](../pools/sounds.md), so a variable can pick the sound:

```ini
Play = PoolSounds[$i]
Stop = PoolSounds[$i]
PoolSounds[$i]->Volume = 0.5
; Every sound of the pool
Stop = PoolSounds[*]
```

Both commands work wherever a command list runs. `[Key]` and `[Preset]` sections do not take them: run a command list that holds them with `Run = CommandList...`.

## Properties

A declared sound answers for its own state through `->`, which makes it a clock to place anything else against. The properties can also be read in the `condition` of a `[Key]` or `[Preset]` section, but not in the initializer of a global. Sound and property names are not case-sensitive.

| Property | Meaning |
| --- | --- |
| `Position` | How far into the sound playback is, in milliseconds, counted from the samples XAudio2 has played rather than from frames. Includes the offset it was started at. Keeps its last value after the sound ends, and is `0` before the first `Play` and after `Stop`. Stays at the start offset while the sound [loads](#loading). No device, platform or user offset is added. |
| `Length` | The length of the file, in whole milliseconds, rounded down. `0` when the file could not be loaded. A sound that is only used through pools reads `0` until its first `Play` has [loaded](#loading) it. An MP3 has its encoder delay and padding removed, see [MP3 Start and End Trimming](#mp3-start-and-end-trimming). |
| `Playing` | `1` from `Play` until the sound ends, is stopped or fails, including while the sound loads. `0` otherwise. |
| `Status` | The state of the sound, as a number. See the values below. |
| `Speed` | The current speed. It starts as the `speed` of the section and can be set, from `0.5` to `2`. |
| `Volume` | The current volume. It starts as the `volume` of the section and can be set, from `0` to `16777216`. |

`Speed` and `Volume` are set in a command list, with `=` or a compound operator:

```ini
SoundMap->Volume = 0.5
SoundMap->Speed += 0.1
```

A value outside the range is clamped. A playing sound changes at once, unless it has `overlap = true`. The new value also counts for later plays, until a reload of the INI brings back the values of the section.

The values of `Status` are:

| Value | Meaning |
| --- | --- |
| `0` | Stopped. |
| `1` | Loading. A streamed sound reads this, and the first `Play` of a sound that was not [loaded](#loading) with the config. |
| `2` | Playing. |
| `3` | Finished, after the sound reached its end. |
| `4` | Failed: the file could not be loaded or read, or the sound could not start. |

A sound that owns its voice reads `4` when its file could not be loaded, also after `Stop`. An overlapping sound reads `1`, `2` or `0`, and never `4`.

```ini
[CommandListBeat]
local $beat = SoundMap->Position / 500
if SoundMap->Playing && SoundMap->Position > SoundMap->Length - 2000
    ; Two seconds left
endif
```

`Position` only answers for a sound that owns its voice, since an overlapping one may have several plays sounding at different points; it reports `0`. `Playing` answers for both. For an overlapping sound it is `1` while any play of that **file** from a section with `overlap = true` still sounds, so two such sections naming one file answer for each other. Plays of the file from other sections are not counted.

A looping sound's `Position` is not wrapped by its length: it keeps counting up through each pass, so it can exceed `Length`. When the whole sound loops, `SoundMap->Position % SoundMap->Length` is the place within the current pass. `Length` is cut to whole milliseconds, so this drifts by up to 1 ms per pass. When the file has a loop region, passes after the first repeat only that region, and the modulo does not give the place.

The position is in the sound's own time, so `speed` does not change what `Position` and `Length` mean.
