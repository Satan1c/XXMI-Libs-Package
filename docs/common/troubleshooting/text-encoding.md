# Non-ASCII Text

INI files are read as UTF-8. Earlier versions damaged non-ASCII characters in the places below, so these now work:

- `condition` and `Run` in key and preset overrides.
- `[Include]` `user_config` paths.
- `[Include]` `exclude_recursive` patterns.
- Shader regex patterns, declarations and replacements.

The warnings `Unmatched value "..."`, `Invalid condition="..."` and `Invalid run="..."` also show non-ASCII characters correctly. If one of them shows garbled characters, save the INI file as UTF-8.

| Symptom | Cause and fix |
| ------- | ------------- |
| `?` in buffer data set with `data = "..."` | The text is stored as one byte per character, so a character above U+00FF becomes `?`. Use characters up to U+00FF, or give the data as numbers. |
| An `exclude_recursive` pattern with `?` misses a file with a non-ASCII name | `?` matches one byte, and a non-ASCII character is several bytes. Use `*` instead. |
| Letter case matters in an `exclude_recursive` pattern | Case is ignored for ASCII letters only. Write non-ASCII letters in the case of the file name. |
