# Sound Pool

A small music player. The variable `$song` picks the song, and each song starts after two seconds of silence, so a mod can show its notes before the music.

```ini
[Constants]
global $song = 0
global $t = 0
PoolSongs[0] = SoundIntro
PoolSongs[1] = SoundTheme
PoolSongs[2] = SoundFinale

[PoolSongs]
pool_size = 3

[SoundIntro]
filename = intro.wav

[SoundTheme]
filename = theme.mp3

[SoundFinale]
filename = finale.mp3
stream = true

[KeyPlay]
Key = F5
Run = CommandListPlay

[CommandListPlay]
Play = PoolSongs[$song], -2000

[KeyNext]
Key = F6
Run = CommandListNext

[CommandListNext]
Stop = PoolSongs[*]
$song = ($song + 1) % PoolSongs->Size
Play = PoolSongs[$song], -2000

[Present]
$t = PoolSongs[$song]->Position
```

## How it works

* The lines in `[Constants]` link each element of `[PoolSongs]` to a sound section.
* `-2000` starts the song 2000 ms before its first sample. A positive number starts that far into the song.
* `$t` runs from `-2000` through `0` into the song. It stays at `-2000` while the file loads, so the two seconds are never cut short.
* `Stop = PoolSongs[*]` stops whichever song plays and loads nothing.
* No line names a song in `Play`, `Stop` or a property, so each one is loaded by its first `Play`. A song that is never picked uses no RAM for its audio.

## Adapting it

* Test `PoolSongs[$song]->Status` to wait for a song to end: it is `1` while the file loads, `2` while the song plays, also during the silence, and `3` after its end.
* `PoolSongs[$song]->Length` reads `0` until the first `Play` has loaded the song.
* `stream = true` keeps a long song out of RAM. The pool lines stay the same.

## Related reference

* [Sounds in pools](../pools/sounds.md)
* [Starting before the sound](../sounds/README.md#starting-before-the-sound)
* [Sound commands](../commands/sound.md)
