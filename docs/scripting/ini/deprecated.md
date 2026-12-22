# Deprecated and removed features

This page lists INI lines from an older `d3dx.ini` or mod that XXMI no longer reads, ignores, has a newer form for, or handles differently from upstream XXMI-Libs.

## Removed

XXMI does not read these keys. A line that is left in the file is ignored without a warning. Delete it.

| Section | Key | What it did | Use instead |
|---|---|---|---|
| `[Logging]` | `dump_all_profiles` | Nothing. The value was never used. | Nothing |
| `[Device]` | `allow_windowcommands` | Nothing. The value was never used. | Nothing |
| `[Device]` | `filter_refresh_rate` | Nothing. The values were never used. | Nothing. `refresh_rate` is a separate setting, not a replacement. |
| `[Hunting]` | `tune_enable` | Nothing. The value was never used. | Nothing |
| `[Hunting]` | `tune_step` | Set the step for the tune keys below. | Nothing |
| `[Hunting]` | `tune1_up`, `tune1_down` to `tune4_up`, `tune4_down` | Changed a number and logged it. Nothing else read the number. | Nothing |

## Accepted but ignored

These lines load without a warning and have no effect. This was already so in upstream XXMI-Libs.

| Where | Line | Notes |
|---|---|---|
| Whole section | `[Stereo]`, `[Profile]`, `[ConvergenceMap]` | No key in these sections is read. |
| Expressions | `sli`, `stereo_active`, `stereo_available` | Always `0`. A condition that needs one of them is never true. |
| `[Hunting]` | `marking_mode = mono` | The selected shader is not highlighted. Use `skip`, `pink` or `original`. |
| `[Hunting]` | `mark_snapshot` | Use `mono_snapshot` in `marking_actions`. |
| `[Hunting]` | `take_screenshot` | No key is bound. |
| `[Rendering]` | `storage_directory` | Nothing is written there. |
| Resource copy | `mono` option | The copy works as it does without the option. |
| `analyse_options` | `mono` | Frame analysis always dumps in mono. |
| `analyse_options` | `log` | The log is always written. |

## Old forms that still work

| Old form | Preferred form | Notes |
|---|---|---|
| `[Logging] calls = 1` | `log_level = info` | `calls` and `debug` are read only when `log_level` is missing or has an unknown value. See [logging](../../common/logging.md). |
| `[Logging] calls = 1` with `debug = 1` | `log_level = debug` | `debug = 1` without `calls = 1` does nothing. |
| `[ShaderOverride] depth_filter = depth_active` or `depth_inactive` | `x = oD`, then test it in the shader | Still filters, and shows an overlay notice. The new form needs a shader edit, see below. |
| `[ShaderOverride] disable_scissor = 1` | `Run = BuiltInCustomShaderDisableScissorClipping` | |
| `[ShaderOverride] disable_scissor = 0` | `Run = BuiltInCustomShaderEnableScissorClipping` | |
| `VertexLimitRaise` in a `[TextureOverride]` section name | `override_vertex_count` with `override_byte_stride` | See [buffer resizing](resources/buffer-resizing.md#legacy-vertexlimitraise-behavior). |
| `analyse_options = dump_rt_jps` | `dump_rt jps` | |
| `analyse_options = dump_rt_dds` | `dump_rt dds buf` | |
| `analyse_options = dump_depth_jps` | `dump_depth jps` | The code marks this as not working yet. |
| `analyse_options = dump_depth_dds` | `dump_depth dds buf` | |
| `analyse_options = dump_tex_jps` | `dump_tex jps` | |
| `analyse_options = dump_tex_dds` | `dump_tex dds buf` | |
| `analyse_options = dump_cb_txt` | `dump_cb txt` | |
| `analyse_options = dump_vb_txt` | `dump_vb txt` | |
| `analyse_options = dump_ib_txt` | `dump_ib txt` | |

See [frame analysis](../../graphics/dx11/frame-analysis.md) for the other options.

To replace `depth_filter`, pass the depth slot to the shader:

```ini
[ShaderOverrideExample]
hash = 0123456789abcdef
x = oD
```

In the shader, `asint(IniParams[0].x) == asint(-0.0)` means that no depth buffer is bound.

## Changed behavior

Compared with upstream XXMI-Libs:

| What | Change | Who is affected | What to do |
|---|---|---|---|
| `[Rendering] cache_resource_data = all` | Also caches shader resource and unordered access buffers. | Files that set `all`. More buffers are held in RAM, and their `Map` calls go through a CPU copy. | To keep the old set, use `vertex_buffer index_buffer constant_buffer`. See [resource data cache](../../graphics/dx11/resource-data-cache.md). |
| `[Rendering] track_region_hashes = 1` | No longer always caches constant buffers. They are cached when a loaded INI file hashes or stores one, or a custom resource. | No mod has to change. `->HashRegion()`, `->SpatialHash()` and `Store` are the only readers of cached constant buffers. | Nothing |
| Shader regex cache files | `*_regex.dat` and `*_regex.bin` are no longer read. `ShaderRegexCache.dat` and `.blob` replace them. | Users with an old cache, and mods that ship one. Shaders are processed again. | Delete the old files. See [shader regex cache](../../graphics/dx11/shader-regex-cache.md). |
| `[Logging] log_level` in an included INI file | Now applies. Upstream read it only from `d3dx.ini`. | Setups where an included file sets it. | Remove it from the included file if you do not want it. `calls` and `debug` still work only in `d3dx.ini`. |

## Example

Before:

```ini
[Logging]
calls = 1
debug = 1
```

After:

```ini
[Logging]
log_level = debug
```
