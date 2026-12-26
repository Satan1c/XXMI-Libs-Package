# Error Codes

Several messages about Windows errors show a description instead of a bare number. A known code has a text, its symbolic name and the hex value, such as `file not found (ERROR_FILE_NOT_FOUND, 0x80070002)`. Other codes show the Windows message, or `unknown error`, followed by the hex value.

| Message | What to do |
| ------- | ---------- |
| `Failed to load custom buffer resource <file>: <error>` | Fix the cause named in `<error>`: check the `filename` of the section and that no other program holds the file. |
| `Failed to substantiate custom <type> [<name>]: <error>` | The GPU resource was not created. For an `invalid argument` error the message lists the keys of the section to check. |
| `Failed to initialize DHash64Gpu: <error>` | The GPU hashing setup failed. Report it with the error text. |
| `Failed to load custom texture resource <file>: <error>` | Fix the cause named in `<error>`: check the `filename`, the image format and that no other program holds the file. |

The error texts are:

| Text | Usual cause |
| ---- | ----------- |
| file not found, folder in the path not found | The path in the INI file is wrong. |
| file is in use by another program, access denied | Close the other program, or check the permissions. |
| file ended unexpectedly, file content is invalid or corrupt, image data is corrupt, image header is invalid | The file is damaged. Export it again. |
| unknown or unsupported image format, unsupported pixel format, no decoder found for this file type | Save the image in another format, such as DDS. |
| file is too large, size calculation overflowed, the dimensions are too large, out of memory | Use a smaller resource. |
| invalid argument, not supported, not supported by the graphics device, not implemented | The combination of keys is not allowed. Check format, type and bind flags. |
| the graphics device was removed, stopped responding, was reset | The driver restarted. Restart the game. |
| invalid call to the graphics API, unspecified failure | Report it with the log. |
