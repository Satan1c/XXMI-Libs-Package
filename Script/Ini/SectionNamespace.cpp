#include "SectionNamespace.h"

#include <algorithm>
#include <cwchar>
#include <cwctype>

namespace xxmi {

std::wstring NamespacedSectionName(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section)
{
	return std::wstring(prefix) + L"\\" + ini_namespace + L"\\" + section.substr(std::wcslen(prefix));
}

std::wstring NamespacedSectionNameLower(const wchar_t *prefix, const std::wstring &ini_namespace, const std::wstring &section)
{
	std::wstring name = NamespacedSectionName(prefix, ini_namespace, section);

	std::transform(name.begin(), name.end(), name.begin(), ::towlower);

	return name;
}

}
