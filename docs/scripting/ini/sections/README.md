# Sections

Every section type that the INI parser registers. The section name decides which parser reads the section.

## Matching

- **Prefix**: the section name starts with the type, ignoring case. `[KeyPause]` is a Key section.
- **Exact**: the name must equal the type, ignoring case. `[Constants]` is the only name that reads as Constants.

## Section types

| Section | Match | Purpose | Page |
| --- | --- | --- | --- |
| `TextureOverride` | Prefix | Matches textures or buffers and changes how they are handled | [texture-override.md](texture-override.md) |
| `ShaderOverride` | Prefix | Runs command lists for a shader hash | [shader-override.md](shader-override.md) |
| `CustomShader` | Prefix | Replaces shader stages and sets pipeline state | [custom-shader.md](custom-shader.md) |
| `ShaderRegex` | Prefix | Rewrites shader code with a PCRE2 pattern | [shader-regex.md](shader-regex.md) |
| `CommandList` | Prefix | Named command list, run by other sections | [Command Lists](../command-lists/README.md) |
| `BuiltInCommandList` | Prefix | Built-in command list provided by the fork | [Constants and Present](constants-and-present.md) |
| `BuiltInCustomShader` | Prefix | Built-in custom shader provided by the fork | [Constants and Present](constants-and-present.md) |
| `Constants` | Exact | Global variables, and a command list that runs when the context is created and on each config reload | [Constants and Present](constants-and-present.md) |
| `Present` | Exact | Command list run for each Present | [Constants and Present](constants-and-present.md) |
| `ClearRenderTargetView` | Exact | Command list run for each render target clear | [Constants and Present](constants-and-present.md) |
| `ClearDepthStencilView` | Exact | Command list run for each depth stencil clear | [Constants and Present](constants-and-present.md) |
| `ClearUnorderedAccessViewUint` | Exact | Command list run for each integer UAV clear | [Constants and Present](constants-and-present.md) |
| `ClearUnorderedAccessViewFloat` | Exact | Command list run for each float UAV clear | [Constants and Present](constants-and-present.md) |
| `Key` | Prefix | Input binding that activates overrides | [Key and Preset](key-and-preset.md) |
| `Preset` | Prefix | Named group of overrides, triggered by a command | [Key and Preset](key-and-preset.md) |
| `Resource` | Prefix | Custom resource | [Resources](../resources/README.md) |
| `Pool` | Prefix | Resource pool | [Pools](../pools/README.md) |
| `Filter` | Prefix | Texture filter | [Filters](../filters/README.md) |
| `Sound` | Prefix | Sound playback | [Sounds](../sounds/README.md) |
| `Include` | Prefix | Lists more INI files to read | [File structure](file-structure.md) |
| `Hunting`, `Logging`, `System`, `Input`, `Device`, `Rendering`, `Loader` | Exact | Global settings | [Global Settings](../../../common/settings/README.md) |

`[Stereo]`, `[Profile]` and `[ConvergenceMap]` are deprecated: they are accepted and ignored. See [Deprecated](../deprecated.md#ignored-sections-and-keys).
Any other section name logs an `Unknown section type` warning.
