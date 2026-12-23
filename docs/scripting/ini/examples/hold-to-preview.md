# Hold to Preview

While a key is held, a texture variant is shown with a short fade-in. When the key is released, the original texture fades back in.

```ini
[Constants]
global $preview = 0

[KeyPreview]
key = F7
type = hold
; Fade in over 300 ms and fade out over 300 ms.
transition = 300
release_transition = 300
transition_type = cosine
$preview = 1

[TextureOverrideCharacter]
hash = 12345678
Run = CommandListPreview

[CommandListPreview]
if $preview > 0
    ps-t3 = ref ResourceCharacterPreview
endif

[ResourceCharacterPreview]
filename = preview.dds
```

The hash is a placeholder. Replace it with the hash of your character's texture.

## How it works

* `type = hold` sets `$preview = 1` while the key is down.
* `transition = 300` moves `$preview` from its old value to `1` over 300 ms, instead of switching at once. `release_transition = 300` moves it back when the key is released.
* `transition_type = cosine` eases the change at both ends. The default is `linear`.
* While the value moves, it is between `0` and `1`. The check `$preview > 0` shows the preview as soon as the fade starts.

## Adapting it

* Change the two transition times to make the fade faster or slower.
* Compare `$preview` with a value such as `0.5` to switch at the middle of the fade instead of at its start.

## Related reference

* [Key and preset sections](../sections/key-and-preset.md)
* [Resource declaration](../resources/resource-declaration.md)
