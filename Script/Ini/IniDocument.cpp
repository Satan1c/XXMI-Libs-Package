#include "IniDocument.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>
#ifndef _WIN32
#include <strings.h> // wcscasecmp (POSIX)
#endif

namespace xxmi {

namespace {

int CompareInsensitive(const std::wstring &x, const std::wstring &y)
{
#ifdef _WIN32
	return _wcsicmp(x.c_str(), y.c_str());
#else
	return wcscasecmp(x.c_str(), y.c_str());
#endif
}

}

// Every key form (string, view, string literal) funnels through one
// case-insensitive compare and one lowercase-then-std::hash path, so all
// lookups produce the same result for the same key text.
namespace {

std::size_t HashInsensitive(const std::wstring_view s)
{
	std::wstring l(s.size(), L'\0');
	std::transform(s.begin(), s.end(), l.begin(), towlower);
	return std::hash<std::wstring>()(l);
}

}

bool WStringInsensitiveLess::operator()(const std::wstring_view x, const std::wstring_view y) const
{
	return CompareInsensitive(std::wstring(x), std::wstring(y)) < 0;
}

std::size_t WStringInsensitiveHash::operator()(std::wstring_view s) const
{
	return HashInsensitive(s);
}

bool WStringInsensitiveEquality::operator()(const std::wstring_view x, const std::wstring_view y) const
{
	return CompareInsensitive(std::wstring(x), std::wstring(y)) == 0;
}

}
