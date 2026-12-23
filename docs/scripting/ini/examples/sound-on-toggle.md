# Sound on Toggle

A toggle key turns a feature on and off. A short sound plays when the feature is switched on, and no sound plays when it is switched off.

```ini
[Constants]
global $feature = 0
global $feature_last = 0

[SoundFeatureOn]
filename = feature_on.wav
volume = 0.5

[KeyFeatureToggle]
key = F8
type = toggle
$feature = 1

[TextureOverrideCharacter]
hash = 12345678
Run = CommandListPlayOnChange

[CommandListPlayOnChange]
if $feature != $feature_last
    if $feature == 1
        play = SoundFeatureOn
    endif
    $feature_last = $feature
endif
```

The hash is a placeholder. Replace it with the hash of your character's texture.

## How it works

* `[SoundFeatureOn]` declares the sound from `feature_on.wav`, with the volume set to `0.5`. Sound sections use the `Sound` prefix.
* `type = toggle` with `$feature = 1` sets `$feature` to `1` on the first press and back to its default on the second press.
* `$feature_last` remembers the value that was seen last. The command list compares it with `$feature`, so it runs the sound only when the value changes.
* `play = SoundFeatureOn` plays the sound. The check `$feature == 1` restricts the sound to the switch-on change.

The sound plays on the next draw of the character after the key press, because the check runs in the texture override.

## Adapting it

* Remove the `if $feature == 1` check to play the sound on both changes.
* Add a second sound section for the switch-off change, and play it in the `else` branch.

## Related reference

* [Sound command](../commands/sound.md)
* [Key and preset sections](../sections/key-and-preset.md)
