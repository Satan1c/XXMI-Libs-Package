# Error Codes

Several messages about Windows errors now show a description instead of a bare number. A known code has a text, its symbolic name and the hex value, such as `file not found (ERROR_FILE_NOT_FOUND, 0x80070002)`. Other codes show the Windows message, or `unknown error`, followed by the hex value.

| Message | What to do |
| ------- | ---------- |
| `Failed to load custom buffer resource <file>: <error>` | Fix the cause named in `<error>`: check the `filename` of the section and that no other program holds the file. |
| `Failed to substantiate custom <type> [<name>]: <error>` | The GPU resource was not created. For an `invalid argument` error the message lists the keys of the section to check. |
| `Failed to initialize DHash64Gpu: <error>` | The GPU hashing setup failed. Report it with the error text. |
