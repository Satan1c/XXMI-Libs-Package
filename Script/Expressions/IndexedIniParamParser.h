#pragma once

// Builds an IndexedIniParam from its text.

#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

#include "../../Core/Expressions/IndexedIniParam.h"

namespace xxmi {

// Parses the expression of an index or bound, returning null once it has reported the error.
// The caller supplies it because only the caller knows how to report a syntax error.
using IndexedBoundParser = std::function<ExpressionNodePtr(const std::wstring &)>;

// On failure, `error` describes the problem for the caller to report.
// `target` is the text from the name to the closing `]`, and `separator` the `:` of a range or npos.
bool ParseIndexedIniParam(std::wstring_view target, size_t separator,
		const IndexedBoundParser &parse_bound, IndexedIniParam &param, std::wstring *error);

// For an assignment target, which is the whole key: it checks the text ends at the closing `]`.
bool ParseIndexedIniParamKey(std::wstring_view key, size_t open,
		const IndexedBoundParser &parse_bound, IndexedIniParam &param, std::wstring *error);

}
