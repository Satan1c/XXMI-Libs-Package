#pragma once

// The text of an indexed ini param: `param[index]`, `x[row]` and the `[first:last]` range form.

#include <cstddef>
#include <string_view>

namespace xxmi {

// The `x` of `x[row]`.
constexpr size_t COMPONENT_NAME_LENGTH = 1;

// Returns the offset of the `[` that opens an index, or 0 if target does not start with one.
size_t IndexedIniParamPrefixLength(std::wstring_view target);

// Returns the offset after the `]` matching the one opened at open, or 0 if unterminated.
// `separator` receives the offset of the `:` of a range, or npos.
size_t ScanIndexedIniParam(std::wstring_view target, size_t open, size_t *separator);

// The ini reader splits a line at its first `=`, which may be inside an index.
// Returns the offset of the `=` that follows the index instead, or `delimiter` for any other line.
size_t FindIndexedIniParamAssignmentDelimiter(std::wstring_view line, size_t delimiter);

}
