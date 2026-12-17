#pragma once

#include <string>

namespace xxmi {

// Returns the text up to (excluding) the newline that ends line max_lines.
inline std::wstring ClipToLines(const std::wstring &text, const size_t max_lines)
{
	size_t end = 0;

	for (size_t line = 0; line < max_lines; line++) {
		end = text.find(L'\n', end);
		if (end == std::wstring::npos)
			return text;
		if (line + 1 < max_lines)
			end++;
	}

	return text.substr(0, end);
}

}
