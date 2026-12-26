# DirectX 11

These pages cover the parts of the DLL that work on Direct3D 11 calls: replacement shaders, shader inputs, resource binds and the loader.

## Supported devices

The DLL wraps `ID3D11Device` to `ID3D11Device5` and `ID3D11DeviceContext` to `ID3D11DeviceContext4`, up to the version that Windows supports.
A game that asks for a version Windows does not support gets `E_NOINTERFACE`.

`D3D11CreateDevice` and `D3D11CreateDeviceAndSwapChain` return the system device, not the wrapper, for WARP and reference devices and for the Microsoft Basic Render Driver.
`D3D11On12CreateDevice` always returns the system device.
When a swap chain is created with such a device, the DLL wraps the device for that swap chain.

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
