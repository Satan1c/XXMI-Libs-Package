# Frame analysis (DirectX 11)

The trigger, options, output folders and file names are described in [Frame analysis](../../common/frame-analysis.md).
This page lists the DirectX 11 specifics.

- File names use the D3D11 stage and register, such as `ps-t0`.
- `deferred_ctx_immediate` and `deferred_ctx_accurate` apply to D3D11 deferred contexts. Their dumps go to `ctx-0x<pointer>` folders.
- `clear_rt` clears render target views and unordered access views.
- 1D and 3D textures are dumped as `.dds`, but not from a deferred context.

Legacy combined values and older forms are listed in [Deprecated and removed features](../../scripting/ini/deprecated.md#old-forms-that-still-work).
