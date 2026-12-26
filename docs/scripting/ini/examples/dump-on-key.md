# Dump on Key

A key press saves the constant buffer of one character to disk. The key is `analyse_frame`, which records one frame. During that frame, a `Dump` line writes the buffer to the frame analysis folder.

Set the key in `d3dx.ini`. Hunting must be on:

```ini
[Hunting]
hunting = 1
analyse_frame = no_modifiers VK_F8
; Write only the log and what the dump line asks for.
analyse_options = log
```

Put the rest in the mod's INI file:

```ini
[ResourceCharacterBuffer]

[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
if frame_analysis
    ; The copy holds only the window of the buffer that is bound to this draw.
    ResourceCharacterBuffer = copy vs-cb1
    Dump = ResourceCharacterBuffer
endif
```

The hashes and the slot `vs-cb1` are placeholders. Replace them with the values from your own frame analysis.

## How it works

* Pressing `F8` starts a frame analysis at the end of the current frame. It covers the next frame, then stops.
* `[ShaderOverrideCharacter]` checks the bound index buffer on each draw of its shader, and the check runs `[TextureOverrideCharacter]` when the hash matches. See [Running the texture sections](README.md#running-the-texture-sections).
* `frame_analysis` is `1` while the analysis runs, so the copy costs nothing in other frames.
* `Dump = ResourceCharacterBuffer` writes the copy to the `FrameAnalysis-<date>` folder. The file name contains the section name and the target name.
* Each matching draw in the frame writes its own `.buf` and `.txt` file.

`Dump` does nothing while no analysis runs. With these settings, a `[Key]` section can therefore run it only with the key of `analyse_frame`: a key press is normally handled between frames, after the last analysis has ended. `Dump` then runs before the recorded frame is drawn, so `ResourceCharacterBuffer` is empty on the first press and holds an old copy later.

## Adapting it

* Dump a texture or a render target in the same way, for example `Dump = dds ps-t0` or `post Dump = dds o0`.
* Set `analyse_options = dump_cb txt` instead of `log` to save the constant buffers of every draw in the frame.

## Related reference

* [Frame analysis](../../../common/frame-analysis.md)
* [Frame analysis commands](../commands/debug.md)
* [Operands](../expressions/operands.md)
