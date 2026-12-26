# Shader Regex Cache

The shader regex cache stores the result of `[ShaderRegex]` analysis for each shader.
A shader found in the cache skips disassembly, pattern matching and reassembly.

The cache is used when `cache_shaders = 1` and `cache_directory` is not empty.

## What is cached

For each analyzed shader, the cache holds:

- The `[ShaderRegex]` groups that matched it, or the fact that none did.
- The patched bytecode, when a group changed the shader.

A shader is looked up by its hash and shader stage.

## Where it is stored

The cache is two files in `cache_directory`:

| File | Holds |
|------|-------|
| `ShaderRegexCache.dat` | index of the cached shaders and their match results |
| `ShaderRegexCache.blob` | patched bytecode |

They replace the `<hash>-<type>_regex.dat` and `.bin` files of earlier builds, which are no longer read.
See [Deprecated and Removed Features](../../scripting/ini/deprecated.md#changed-behavior).

## Settings

The keys are in the `[Rendering]` section of `d3dx.ini`.

| Key | Default | Description |
|-----|---------|-------------|
| `disable_shader_regex_cache` | `0` | `1` stops both reading and writing the cache. The files are not deleted. |
| `shader_cache_read_ahead` | `131072` | Bytes read ahead from the blob file. `0` turns read-ahead off. A negative value is set to `0` and a value above `4194304` (4 MiB) is set to 4 MiB, both with a warning. |

Give each game its own `cache_directory`. The files are not locked, so two games that run at the same time and share them can damage the cache.

To repair a damaged cache, delete `ShaderRegexCache.dat` and `ShaderRegexCache.blob`.

## Checking a change against a full analysis

To analyze every shader again while you work on a pattern:

```ini
[Rendering]
disable_shader_regex_cache = 1
```

- Cached results are ignored and no new results are written.
- The existing cache files stay on disk.

## When the cache is discarded

The cache belongs to one generation, which is a hash of:

- The name and every line of each `[ShaderRegex...]` section.
- The `[Rendering]` keys `disassemble_undecipherable_custom_data` and `patch_assembly_cb_offsets`.

A cache from another generation, from another cache format version or with a damaged index is not used.
The first write after that replaces it with a new cache.

## ShaderFixes file list

The DLL lists the files in `override_directory` when it loads the config and on `reload_fixes` (F10 in the shipped `d3dx.ini`).
At shader creation it looks only for replacement files in that list.
A file that you add by hand while the game runs is used after the next reload.
Files that the DLL writes itself are added to the list.

## Log and overlay messages

Lines marked Warning in the table are warnings; the other log lines are at `info` level.

| Message | Meaning |
|---------|---------|
| `ShaderRegexCache: loaded <N> records from <path> (blob <size>, generation <hash>)` | An existing cache is in use. |
| `ShaderRegexCache: cache not present or stale at <path>; creating generation <hash>` | A new cache replaces a missing or stale one. |
| `ShaderRegexCache: cache created at <path> (generation <hash>)` | A new cache was created. |
| `ShaderRegexCache: invalid cache <path>, recreating for generation <hash>` | Warning. The existing cache cannot be used. |
| `ShaderRegexCache: per-frame flush FAILED`, `reload flush FAILED` | Warning. The cache could not be written. |
| `BlobStore: ... FAILED (last error <code>)` | Warning. A file operation on the index or the blob failed. |
| Other `ShaderRegexCache:` warnings | Warning. A result could not be saved; the shader is analyzed again at the next launch. |
| `ShaderRegex output for <hash>-<type> failed bytecode container or stage validation; cache entry skipped` | Warning, also shown in the overlay with `show_warnings` on. The result is not cached. |
| `<hash>-<type> <sections>: patch not cached because of the parse errors` | Overlay notice. The patched shader is used, but it is not cached. |
| `<hash>-<type> <sections>: shader not cached because a regex failed with an error` | Overlay notice. The shader is analyzed again at the next launch. |
| `ShaderFixes index: <N> entries` | The `override_directory` file list was built. |
| `ShaderFixes index: unable to list <path>, error <code>` | The directory could not be listed. |
| `ShaderFixes index unavailable, probing the file system for each shader` | Replacement files are looked up on disk for each shader. |
