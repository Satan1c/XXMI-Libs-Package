# Deprecated and removed features

This page lists INI lines from an older `d3dx.ini` or mod that XXMI no longer reads, ignores, has a newer form for, or handles differently from upstream XXMI-Libs.

## Ignored sections and keys

Old `d3dx.ini` and mod files still have these names. XXMI accepts them without a warning and ignores them: nothing in them runs, and the lines around them work as before.
With `log_level = info` or `debug`, the log gets one line for each file that has any, such as `Ignored deprecated lines: [Profile], [Stereo] @ [Mods\Example.ini]`. For `d3dx.ini` the brackets at the end are empty.
You can delete these lines. A misspelt section name still logs `Unknown section type`.

| Section | Key | What it did | Use instead |
|---|---|---|---|
| `[Stereo]` | Whole section | 3D Vision settings. | Nothing |
| `[Profile]` | Whole section | NVIDIA driver profile settings. | Nothing |
| `[ConvergenceMap]` | Whole section | 3D Vision convergence settings. | Nothing |
| `[Logging]` | `input` | Logged input key actions. | Nothing |
| `[Logging]` | `dump_all_profiles` | Nothing. The value was never used. | Nothing |
| `[System]` | `proxy_d3d11` | Loaded another wrapper DLL instead of the system `d3d11.dll`. | Nothing |
| `[System]` | `load_library_redirect` | Sent `LoadLibrary` calls for `d3d11.dll` and `nvapi.dll` to the game folder. | Nothing |
| `[System]` | `hook` | Chose the D3D11 objects to hook instead of wrap. | Nothing |
| `[System]` | `allow_check_interface`, `allow_create_device`, `allow_platform_update` | Allowed device and interface requests that 3DMigoto refused by default. | Nothing |
| `[Device]` | `allow_windowcommands` | Nothing. The value was never used. | Nothing |
| `[Device]` | `filter_refresh_rate` | Nothing. The values were never used. | Nothing. `refresh_rate` is a separate setting, not a replacement. |
| `[Device]` | `force_stereo` | Forced 3D Vision on. | Nothing |
| `[Device]` | `upscaling`, `upscale_mode`, `cursor_upscaling_bypass` | Upscaled the game to another resolution. | Nothing |
| `[Rendering]` | `stereo_params` | Set the register of the `StereoParams` texture. | Nothing |
| `[Rendering]` | `storage_directory` | Set an output folder of the old `d3dcompiler` wrapper DLL. | Nothing |
| `[Rendering]` | `fix_sv_position`, `fix_InvTransform`, `fix_ObjectPosition1`, `fix_ObjectPosition1Multiplier`, `fix_ObjectPosition2`, `fix_ObjectPosition2Multiplier`, `fix_MatrixOperand1`, `fix_MatrixOperand1Multiplier` | Changed decompiled shaders for 3D Vision stereo. | Nothing |
| `[Hunting]` | `mark_snapshot` | Took a screenshot when a shader was marked. | `mono_snapshot` in `marking_actions` |
| `[Hunting]` | `take_screenshot` | Bound a key that took a 3D Vision screenshot. | Nothing |
| `[Hunting]` | `tune_enable` | Nothing. The value was never used. | Nothing |
| `[Hunting]` | `tune_step` | Set the step for the tune keys below. | Nothing |
| `[Hunting]` | `tune1_up`, `tune1_down`, `tune2_up`, `tune2_down`, `tune3_up`, `tune3_down`, `tune4_up`, `tune4_down` | Changed a number and logged it. Nothing else read the number. | Nothing |
| `[Key*]`, `[Preset*]` and command lists | `separation`, `convergence` | Set the 3D Vision separation and convergence. | Nothing |
| `[TextureOverride*]` | `StereoMode` | Set the 3D Vision mode of a texture. | Nothing |
| `[Resource*]` | `mode` | Set whether a custom resource was mono or stereo. | Nothing |

Other 3D Vision commands in a command list, such as `direct_mode_eye`, still log `Unrecognised entry`, because the rest of the list may depend on them.

## Accepted values without effect

These words and values load without a warning and have no effect. This was already so in upstream XXMI-Libs.

| Where | Line | Notes |
|---|---|---|
| Expressions | `sli`, `stereo_active`, `stereo_available` | Always `0`. A condition that needs one of them is never true. |
| `[Hunting]` | `marking_mode = mono` | The selected shader is not highlighted. Use `skip`, `pink` or `original`. |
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
| `analyse_options = dump_depth_jps` | `dump_depth jps` | Writes no depth buffer, because a depth format cannot be saved as JPEG. Use `dump_depth dds`. |
| `analyse_options = dump_depth_dds` | `dump_depth dds buf` | |
| `analyse_options = dump_tex_jps` | `dump_tex jps` | |
| `analyse_options = dump_tex_dds` | `dump_tex dds buf` | |
| `analyse_options = dump_cb_txt` | `dump_cb txt` | |
| `analyse_options = dump_vb_txt` | `dump_vb txt` | |
| `analyse_options = dump_ib_txt` | `dump_ib txt` | |

See [frame analysis options](../../common/frame-analysis.md#options) for the other options.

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
| Shader with a `_replace.txt` file and a compiled assembly `.bin` file | When the game creates the shader, `_replace.txt` now wins. | ShaderFixes folders that hold both for one shader. | Delete the file you do not want. See [load order](../../graphics/dx11/shader-fixes.md#load-order). |
| `[Logging] log_level` in an included INI file | Now applies. Upstream read it only from `d3dx.ini`. | Setups where an included file sets it. | Remove it from the included file if you do not want it. Other keys, such as `calls` and `debug`, still work only in `d3dx.ini`. See [logging settings](../../common/settings/logging.md#keys). |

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
