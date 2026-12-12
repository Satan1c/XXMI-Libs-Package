#pragma once

#include <algorithm>
#include <cwctype>
#include <string_view>

namespace xxmi {

inline bool StartsWithNoCase(std::wstring_view text, std::wstring_view prefix)
{
	return text.size() >= prefix.size() &&
		std::equal(prefix.begin(), prefix.end(), text.begin(),
			[](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
}

}
