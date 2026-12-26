#pragma once

#include <cwchar>
#include <optional>

namespace xxmi {

// Empty unless the hex number is all of the text.
inline std::optional<unsigned> ParseWholeHex(const wchar_t *text)
{
	wchar_t *end;
	const unsigned long value = std::wcstoul(text, &end, 16);

	if (end == text || *end)
		return std::nullopt;

	return static_cast<unsigned>(value);
}

}
