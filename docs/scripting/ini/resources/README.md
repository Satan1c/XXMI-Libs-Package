# Resources

**XXMI DLL** extends 3DMigoto resource handling with additional metadata access and support for working with buffer regions.

## When to Use

Use a Resource section to bind a replacement buffer or texture in place of one the game uses, or to create a buffer or texture the game does not have. The section declares the resource, and command lists bind it by name.

## Topics

* [Resource Declaration](resource-declaration.md) - the keys of a `[Resource*]` section: type, format, filename, initial data, flags and sizes
* [Resource Options](resource-options.md) - copies per frame, color space and the UAV counter
* [Resource Metadata](resource-metadata.md) - resource identity and attributes such as size, stride, offset, region and spatial hashes
* [Resource Regions](resource-regions.md) - existing buffer regions and explicit regions for `copy` and `ref` operations
* [Slot Indexing](slot-indexing.md) - dynamic slot indices and slot ranges
* [Game Bindings](game-bindings.md) - `src-ps-t0` and the other slots as the game bound them, whatever a mod has bound since
* [Stream Output](stream-output.md) - binding `so0` to `so3`, the bind flags they need, and what D3D11 does not report back
* [Buffer Resizing](buffer-resizing.md) - buffer size override options, including vertex count and stride
