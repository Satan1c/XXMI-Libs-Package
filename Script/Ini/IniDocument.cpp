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

bool WStringInsensitiveLess::operator()(const std::wstring &x, const std::wstring &y) const
{
	return CompareInsensitive(x, y) < 0;
}

std::size_t WStringInsensitiveHash::operator()(const std::wstring &s) const
{
	std::wstring l;
	std::hash<std::wstring> whash;

	l.resize(s.size());
	std::transform(s.begin(), s.end(), l.begin(), ::towlower);
	return whash(l);
}

bool WStringInsensitiveEquality::operator()(const std::wstring &x, const std::wstring &y) const
{
	return CompareInsensitive(x, y) == 0;
}

}
