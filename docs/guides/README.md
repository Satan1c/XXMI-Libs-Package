# Guides

The guides teach by doing. Most of them build a small mod in steps.
Read them in this order. Later guides reuse files from earlier ones.
The guides that build a mod show the complete INI for that mod only. If you put two guides in one `mod.ini`, merge the sections that have the same name. XXMI reads only the first one and logs `Duplicate section found`. Global sections, such as `[Constants]` and `[Present]`, may repeat in a `mod.ini`: XXMI reads all of them.

| # | Guide | What it teaches |
|---|-------|-----------------|
| 1 | [Getting Started](getting-started.md) | The mod folder, logging, a key section, and how to check that a mod loads. |
| 2 | [Replace a Texture](replace-a-texture.md) | Matching a shader and a texture by hash, and binding a file in its place. |
| 3 | [Replace a Mesh](replace-a-mesh.md) | Replacing the vertex and index buffers of a mesh and drawing it. |
| 4 | [Edit a Shader](edit-a-shader.md) | Marking a game shader, editing the HLSL file, and reloading it. |
| 5 | [Toggles and Variants](toggles-and-variants.md) | Cycle and toggle keys, and reading a variable in a shader through IniParams. |
| 6 | [Custom Shader Pass](custom-shader-pass.md) | Declaring a custom pixel shader in INI and drawing an object again with it. |
| 7 | [Shader Regex Patch](shader-regex-patch.md) | Patching shader assembly with a regular expression. |
| 8 | [Track Objects with Pools](track-objects-with-pools.md) | Storing one buffer per object and reading it on the next frame. |
| 9 | [Play Sounds](play-sounds.md) | Declaring a sound and playing or stopping it from keys. |
| 10 | [Debug a Mod](debug-a-mod.md) | The log, warnings, frame analysis, and live reload. |
| 11 | [Performance Tips](performance.md) | How often INI lines run, what they cost, and how to find an expensive one. |
