# Examples

Practical scripts that combine several INI features. Each page has the full INI, a walk-through of how it works and notes on adapting it.

| Example | What it shows | Features used | Difficulty |
|---------|---------------|---------------|------------|
| [Cycle Outfits](cycle-outfits.md) | One key steps through texture variants and keeps the choice between sessions | Cycle key, `persist` global, `if`/`elif` | Beginner |
| [Hold to Preview](hold-to-preview.md) | A preview texture shows while a key is held | Hold key, `if`, `post` restore | Beginner |
| [Hide Draw by Index Range](hide-draw-by-index-range.md) | Skips one part of a mesh by its first index and index count | `match_first_index`, `match_index_count`, `handling = skip` | Beginner |
| [Conditional Draw](conditional-draw.md) | Chooses a vertex buffer from the index count of the draw | `index_count` operand, `if`/`elif`, `post` restore | Beginner |
| [Sound on Toggle](sound-on-toggle.md) | Plays a sound when a toggle key switches a feature on | Toggle key, `Run` in a key section, `Play` | Beginner |
| [Sound Pool](sound-pool.md) | Plays the song that a variable picks, after two seconds of silence | Sounds in a pool, `Play` with a negative start, `Stop`, `->Position` | Beginner |
| [Dump on Key](dump-on-key.md) | Saves a constant buffer to the frame analysis folder on a key press | `analyse_frame` key, `frame_analysis` operand, `copy`, `Dump` | Beginner |
| [Binary Flags](binary-flags.md) | Stores up to 24 on/off flags in one variable | `local`, bitwise operators, `if`/`else` | Intermediate |
| [Buffer From Data](buffer-from-data.md) | Defines a lookup buffer inside the INI file and reads it in a shader | `data` on a buffer, `ps-t` binding | Intermediate |
| [Copy Render Target](copy-render-target.md) | Copies a render target and binds it in a later pass | `post` copy from `o0`, `ref` binding | Intermediate |
| [Compute Pass](compute-pass.md) | Runs a compute shader that writes into a buffer | `cs` custom shader, `cs-u0`, `Dispatch` | Intermediate |
| [Pool-Based Tracker](pool-based-tracker.md) | Keeps the results of the last two frames | Ring pool, `post` copy, `FRAME_NUMBER` index, `max_copies_per_frame` | Intermediate |
| [Slot Range Capture](slot-range-capture.md) | Captures and restores a range of texture slots | Pool with slot ranges, `ref`, `post` restore | Intermediate |
| [Constant Buffer Region](constant-buffer-region.md) | Binds part of a constant buffer | `->Offset`, `->Size`, `->Region` | Intermediate |
| [Command List Callbacks](command-list-callbacks.md) | Lets other namespaces attach to a hook in a library | Namespaces, `CommandList\...` references | Advanced |
| [Per-Object State](per-object-state.md) | Keeps the previous transform of each instance | FIFO pool, expiration, pool variables | Advanced |
| [GPU Readback](gpu-readback.md) | Reads a value from a GPU resource with `Store` | `Store`, `cache_resource_data`, custom result buffer | Advanced |
| [Slot Scan](slot-scan.md) | Searches texture slots for a format with a recursive command list | Dynamic slot index, `->Format`, recursion | Advanced |
| [Custom Textures Filtering](custom-textures-filtering.md) | Replaces the texture whose dHash is closest to a filter hash | `match_dhash`, `->HammingDistance`, slot loop, callbacks | Advanced |

## Running the texture sections

A `[TextureOverride]` section does not run by itself. It runs when a `CheckTextureOverride` line checks a slot and the resource in that slot has the hash of the section. Most examples therefore start with a pair of sections:

```ini
[ShaderOverrideCharacter]
; Placeholder: the hash of the shader that draws the character.
hash = 0123456789abcdef
CheckTextureOverride = ib

[TextureOverrideCharacter]
; Placeholder: the hash of the character's index buffer.
hash = 12345678
```

* The check runs before each draw. It runs again after the draw when a loaded `[TextureOverride]` section has a `post` line.
* Each run looks at what is bound at that moment. Check a slot that the section does not replace, such as `ib`. If the section replaced the checked slot, the hash would not match after the draw, and the `post` lines would not run.
* Leave out the `[ShaderOverride]` section when another INI file already checks `ib` for the same shader. With two checks the sections run twice, and the second run would save the mod's own textures as the game's.
