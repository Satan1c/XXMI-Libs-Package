# Sound Pool

One key steps through several sounds. Each press stops the last sound and plays the next one. The variable `$i` picks the sound, so no `if` per sound is needed.

```ini
[Constants]
global $i = 0
PoolVoices[0] = SoundHello
PoolVoices[1] = SoundLaugh
PoolVoices[2] = SoundGoodbye

[PoolVoices]
pool_size = 3

[SoundHello]
filename = hello.wav

[SoundLaugh]
filename = laugh.wav

[SoundGoodbye]
filename = goodbye.mp3

[KeyNextVoice]
Key = F5
Run = CommandListNextVoice

[CommandListNextVoice]
Stop = PoolVoices[$i]
$i = ($i + 1) % PoolVoices->Size
PoolVoices[$i]->Volume = 0.5
Play = PoolVoices[$i]
```

## How it works

* The lines in `[Constants]` link each element of `[PoolVoices]` to a sound section.
* `Stop = PoolVoices[$i]` runs before `$i` changes, so it stops the sound of the last press. It does nothing when that sound has ended.
* `PoolVoices->Size` is `3`, so `$i` goes `1`, `2`, `0` and around again. The first press plays `SoundLaugh`.
* `PoolVoices[$i]->Volume` sets the volume of the sound in the element. The index is evaluated on each line.
* No line names a sound in `Play`, `Stop` or a property, so each file is decoded by its first `Play` on a worker thread. A sound that is never picked uses no RAM for its audio.

## Adapting it

* Start `$i` at `2` to play `SoundHello` on the first press.
* Test `PoolVoices[$i]->Status` to wait for a sound to end: it is `1` while the file is decoded, `2` while the sound plays and `3` after its end.
* For long music, add `stream = true` to the sound section. The pool lines stay the same.

## Related reference

* [Sounds in pools](../pools/sounds.md)
* [Sound commands](../commands/sound.md)
* [Sound sections](../sounds/README.md)
