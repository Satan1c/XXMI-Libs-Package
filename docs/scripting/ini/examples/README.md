# Examples

Practical scripts that combine several INI features. Each page has the full INI, a walk-through of how it works and notes on adapting it.

| Example | What it shows | Features used | Difficulty |
|---------|---------------|---------------|------------|
| [Cycle Outfits](cycle-outfits.md) | One key steps through texture variants and keeps the choice between sessions | Cycle key, `persist` global, `if`/`elif` | Beginner |
| [Hold to Preview](hold-to-preview.md) | A texture shows while a key is held, with a fade in and out | Hold key, `transition`, `release_transition` | Beginner |
| [Hide Draw by Index Range](hide-draw-by-index-range.md) | Skips one part of a mesh by its first index and index count | `match_first_index`, `match_index_count`, `handling = skip` | Beginner |
| [Conditional Draw](conditional-draw.md) | Chooses a vertex buffer from the index count of the draw | `index_count` operand, `if`/`elif`/`else` | Beginner |
| [Sound on Toggle](sound-on-toggle.md) | Plays a sound when a toggled variable changes | Toggle key, `play`, change detection with a second variable | Beginner |
| [Dump on Key](dump-on-key.md) | Saves a copied buffer to the frame analysis folder on a key press | `copy`, `dump`, frame analysis | Beginner |
| [Binary Flags](binary-flags.md) | Stores up to 24 on/off flags in one variable | `local`, bitwise operators, `if`/`else` | Intermediate |
| [Buffer From Data](buffer-from-data.md) | Defines a lookup buffer inside the INI file and reads it in a shader | `data` on a buffer, `ps-t` binding | Intermediate |
| [Copy Render Target](copy-render-target.md) | Copies a render target and binds it in a later pass | `post` copy from `o0`, `ref` binding | Intermediate |
| [Compute Pass](compute-pass.md) | Runs a compute shader that writes into a buffer | `cs` custom shader, `cs-u0`, `dispatch` | Intermediate |
| [Pool-Based Tracker](pool-based-tracker.md) | Keeps the results of the last two frames | Ring pool, `post` copy, `FRAME_NUMBER` index | Intermediate |
| [Slot Range Capture](slot-range-capture.md) | Captures and restores a range of texture slots | Pool with slot ranges, `ref`, `post` restore | Intermediate |
| [Constant Buffer Region](constant-buffer-region.md) | Binds part of a constant buffer | `->Offset`, `->Size`, `->Region` | Intermediate |
| [Command List Callbacks](command-list-callbacks.md) | Lets other namespaces attach to a hook in a library | Namespaces, `CommandList\...` references | Advanced |
| [Per-Object State](per-object-state.md) | Keeps the previous transform of each instance | FIFO pool, expiration, pool variables | Advanced |
| [GPU Readback](gpu-readback.md) | Reads a value from a GPU resource with `Store` | `Store`, `cache_resource_data`, custom result buffer | Advanced |
| [Slot Scan](slot-scan.md) | Searches texture slots for a format with a recursive command list | Dynamic slot index, `->Format`, recursion | Advanced |
| [Custom Textures Filtering](custom-textures-filtering.md) | Replaces textures whose dHash is close to a filter hash | `match_dhash`, `->HammingDistance`, slot loop | Advanced |
