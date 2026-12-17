#pragma once

#include "../../Core/TextCompare.h"

#include <string_view>

namespace xxmi {

// Length of a leading "post " or "pre " command list keyword, or 0 if there is none.
// Sets `post` when it is given and a keyword was found.
inline size_t TimingPrefixLength(const std::wstring_view key, bool *post = nullptr)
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
