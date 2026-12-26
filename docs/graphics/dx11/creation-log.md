# Shader Creation Log Lines

Lines about the creation of shaders (the call, the shader hash and the result), buffers, textures, views and rasterizer states are written only at the `debug` log level. Some lines, such as `Shader handle ... reused`, stay at `info`.

```ini
[Logging]
log_level = debug
```

The values of `log_level` are described in [`d3dx.ini`](../../../Dependencies/d3dx.ini).
