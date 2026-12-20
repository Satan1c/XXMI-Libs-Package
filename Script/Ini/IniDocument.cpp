#include "Script/Ini/IniDocument.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace xxmi {

namespace {

// Same order as wcscasecmp on NUL terminated text (the end of a view counts as NUL),
// without copying the views to get terminators.
int CompareInsensitive(const std::wstring_view x, const std::wstring_view y)
{
	for (std::size_t i = 0;; ++i) {
		const std::wint_t a = towlower(i < x.size() ? x[i] : L'\0');
		const std::wint_t b = towlower(i < y.size() ? y[i] : L'\0');

		if (a != b)
			return a < b ? -1 : 1;

		if (a == L'\0')
			return 0;
	}
}

}

// Every key form (string, view,
// string literal) funnels through one case-insensitive compare and one lowercase-then-std::hash path,
// so all lookups produce the same result for the same key text.
namespace {

std::size_t HashInsensitive(const std::wstring_view s)
{
	std::wstring l(s.size(), L'\0');
	std::ranges::transform(s, l.begin(), towlower);
	return std::hash<std::wstring>()(l);
}

}

bool WStringInsensitiveLess::operator()(const std::wstring_view x, const std::wstring_view y) const
{
	return CompareInsensitive(x, y) < 0;
}

std::size_t WStringInsensitiveHash::operator()(const std::wstring_view s) const
{
	return HashInsensitive(s);
}

bool WStringInsensitiveEquality::operator()(const std::wstring_view x, const std::wstring_view y) const
{
	return CompareInsensitive(x, y) == 0;
}

}
