#pragma once

#include <string>

#include "CustomResourceDesc.h"

namespace xxmi {

// Returned by ParseDxgiFormatCode for text that is neither a name nor an allowed number:
// UNKNOWN (0) is a valid format, so it cannot signal the error.
constexpr DxgiFormatCode kDxgiFormatInvalid = -1;

const char *DxgiFormatName(unsigned int code);

DxgiFormatCode ParseDxgiFormatCode(const char *text, bool allow_numeric);
DxgiFormatCode ParseDxgiFormatCode(const wchar_t *text, bool allow_numeric);

}
