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

// Length of a leading "post " or "pre " command list keyword, or 0 if there is none.
// Sets `post` when it is given and a keyword was found.
inline size_t TimingPrefixLength(std::wstring_view key, bool *post = nullptr)
{
	constexpr std::wstring_view post_prefix = L"post ";
	constexpr std::wstring_view pre_prefix = L"pre ";

	if (StartsWithNoCase(key, post_prefix)) {
		if (post)
			*post = true;
		return post_prefix.size();
	}

	if (StartsWithNoCase(key, pre_prefix)) {
		if (post)
			*post = false;
		return pre_prefix.size();
	}

	return 0;
}

}
