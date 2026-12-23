# DirectX 11

These pages cover the parts of the DLL that work on Direct3D 11 calls: replacement shaders, shader inputs, resource binds and the loader.

## Shaders

- [Shader fixes](shader-fixes.md): replacement shaders in the ShaderFixes folder, their file names, load order and reload.
- [IniParams in shaders](ini-params-in-shaders.md): reading INI values from HLSL.
- [Shader regex cache](shader-regex-cache.md): cached results of `[ShaderRegex]` analysis.

## Binds

- [Binding slots](binding-slots.md): the slot types and the limits that Direct3D 11 sets.
- [Unordered access views](unordered-access-views.md): UAV resources and the keys that control them.
- [Pending binds](pending-binds.md): how INI binds are sent to Direct3D 11.
- [Stream output](../../scripting/ini/resources/stream-output.md): capturing geometry, in the scripting reference.

## Loader

- [Loader exports and injector](loader-exports.md): the functions the DLL exports and the injector API.

## Other pages

- [Creation log](creation-log.md)
- [Overlay](overlay.md)
- [Frame analysis](frame-analysis.md)
- [Async loading](async-loading.md)
- [Resource data cache](resource-data-cache.md)
- [PCRE2 JIT](pcre2-jit.md)
- [DXBC bounds checks](dxbc-bounds-checks.md)
