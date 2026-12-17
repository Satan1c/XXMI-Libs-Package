#include "IndexedIniParamText.h"

#include <cwctype>

#include "ExpressionLexer.h"
#include "../../Core/TextCompare.h"
#include "../Ini/TimingPrefix.h"

namespace xxmi {

namespace {

constexpr std::wstring_view PARAM_NAME = L"param";
constexpr std::wstring_view POOL_KEYWORD = L"pool";
constexpr std::wstring_view RESOURCE_KEYWORD = L"resource";

bool KeywordPrecedes(const std::wstring_view target, const size_t pos, const std::wstring_view keyword)
{
	return pos > keyword.size() && StartsWithNoCase(target.substr(pos - keyword.size()), keyword);
}

bool StartsIniParamIndexNamespace(const std::wstring_view target, size_t pos)
{
	if (target[pos] != L'\\')
		return false;

	// Resource and pool references can put their type prefix before the namespace.
	if (KeywordPrecedes(target, pos, POOL_KEYWORD))
		pos -= POOL_KEYWORD.size();
	else if (KeywordPrecedes(target, pos, RESOURCE_KEYWORD))
		pos -= RESOURCE_KEYWORD.size();

	const wchar_t previous = target[pos - 1];
	return is_operator_char(previous) || std::iswspace(previous) ||
		std::wstring_view(L"$@#,:").find(previous) != std::wstring_view::npos;
}

}

size_t IndexedIniParamPrefixLength(const std::wstring_view target)
{
	if (target.size() > PARAM_NAME.size() && target[PARAM_NAME.size()] == L'[' &&
		StartsWithNoCase(target, PARAM_NAME))
		return PARAM_NAME.size();

	if (target.size() > COMPONENT_NAME_LENGTH && target[COMPONENT_NAME_LENGTH] == L'[' &&
		std::wstring_view(L"xyzwXYZW").find(target[0]) != std::wstring_view::npos)
		return COMPONENT_NAME_LENGTH;

	return 0;
}

size_t ScanIndexedIniParam(std::wstring_view target, const size_t open, size_t *separator)
{
	size_t brackets = 1;
	size_t parentheses = 0;

	*separator = std::wstring_view::npos;

	for (size_t i = open + 1; i < target.size(); ++i) {
		// Explicit parent namespaces may contain bracket or separator characters.
		if (StartsIniParamIndexNamespace(target, i)) {
			size_t end = target.find(L'\\', i + 1);
			if (end != std::wstring_view::npos) {
				i = end;
				continue;
			}
		}

		switch (target[i]) {
			case L'[':
				++brackets;
				break;
			case L']':
				if (--brackets == 0)
					return i + 1;
				break;
			case L'(':
				++parentheses;
				break;
			case L')':
				if (parentheses)
					--parentheses;
				break;
			case L':':
				if (brackets == 1 && parentheses == 0 && *separator == std::wstring_view::npos)
					*separator = i;
				break;
		}
	}

	return 0;
}

size_t FindIndexedIniParamAssignmentDelimiter(std::wstring_view line, const size_t delimiter)
{
	const size_t prefix = TimingPrefixLength(line);

	const auto target = line.substr(prefix);
	const size_t open = IndexedIniParamPrefixLength(target);
	if (!open || prefix + open >= delimiter)
		return delimiter;

	size_t separator;
	size_t end = ScanIndexedIniParam(target, open, &separator);
	// An equality or comparison inside an index is part of the assignment target.
	if (end && delimiter < prefix + end)
		return line.find(L'=', prefix + end);

	return delimiter;
}

}
