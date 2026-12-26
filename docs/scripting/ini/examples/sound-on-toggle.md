# Sound on Toggle

A toggle key turns a feature on and off. A short sound plays when the feature is switched on, and no sound plays when it is switched off.

```ini
[Constants]
global $feature = 0

[SoundFeatureOn]
filename = feature_on.wav
volume = 0.5

[KeyFeatureToggle]
Key = F5
type = toggle
$feature = 1
Run = CommandListFeatureSound

[CommandListFeatureSound]
Play = SoundFeatureOn
```

## How it works

* `[SoundFeatureOn]` declares the sound from `feature_on.wav`, with the volume set to `0.5`. Sound sections use the `Sound` prefix.
* `type = toggle` with `$feature = 1` sets `$feature` to `1` on the first press. The second press writes back the value it had before.
* A key section reads only `Run`, variables, IniParams and its own options. A `Play` line there does nothing, so it goes in a command list that `Run` names.
* The key runs the pre part of the command list when it switches on, and the post part when it switches off.
* `Play` without a prefix runs only in the pre part, so it plays on the switch-on press.

Any command list can test `$feature`, for example with `if $feature`.

## Adapting it

* Add a second line, `post Play = SoundFeatureOn`, to play the same sound on both presses.
* Declare a second sound and add `post Play = SoundFeatureOff` to play it when the feature is switched off.

## Related reference

* [Sound commands](../commands/sound.md)
* [Sound sections](../sounds/README.md)
* [Key and preset sections](../sections/key-and-preset.md)
