#pragma once

#include <string>
#include <windows.h>

// Plain-words text for an HRESULT, ending in the symbolic name and hex code for bug reports:
// "file not found (ERROR_FILE_NOT_FOUND, 0x80070002)".
// Only for failure paths: it formats a message and allocates.
std::wstring describe_hresult(HRESULT hr);
