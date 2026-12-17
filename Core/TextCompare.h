#pragma once

#include <algorithm>
#include <cwctype>
#include <string_view>

namespace xxmi {

inline bool StartsWithNoCase(const std::wstring_view text, const std::wstring_view prefix)
{
	return text.size() >= prefix.size() &&
		std::equal(prefix.begin(), prefix.end(), text.begin(),
			[](const wchar_t a, const wchar_t b) { return std::towlower(a) == std::towlower(b); });
}

}
