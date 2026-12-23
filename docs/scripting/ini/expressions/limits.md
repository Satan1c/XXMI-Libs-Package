# Limits

INI values have a fixed maximum length, and the number of IniParams has a fixed and a recommended maximum.

## IniParams

An IniParam can have at most **16384** rows. The highest row number of an IniParam in use sets the size of the IniParams texture. More than **256** rows log `NOTICE: <count> requested IniParams exceeds the recommended 256`, and the rows still work.

## INI Value Length

Some settings are read into a fixed buffer of 260 characters. A longer value is cut to 259 characters, and the warning `"key=value" too long` is logged with the section name. The warning shows the whole line, so a long value is repeated in the log. Keep long paths and lists short.

The settings with this limit include:

- `[Resource]`: `filename`, `format`, `bind_flags`, `misc_flags`.
- `[TextureOverride]`: `Iteration` and the `match_` keys, except `match_priority`.
- `[Filter]`: `match_format`.
- `[ShaderOverride]`: `model`.
- `[CustomShader]`: shader paths, `flags`, `blend`, `alpha`, `stencil_front`, `stencil_back`, `topology`, `sampler`.
- `[Key]` and `[Preset]`: `condition` and `Run`, except in a cycle, which has no limit.
- `[Rendering]`: `override_directory`, `cache_directory`, `cache_resource_data` and the text values of the `fix_` keys.
- `[Hunting]`: `marking_actions` and `analyse_options`.
- Any setting that takes one name from a fixed list, except `transition_type` and `release_transition_type`, which have no limit.

Command lines and `data` have no such limit.
