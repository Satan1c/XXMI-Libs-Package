#include "IndexedIniParamParser.h"

#include "ExpressionParser.h"
#include "IndexedIniParamText.h"

namespace xxmi {

namespace {

bool ParseBound(IndexedIniParamBound &bound, std::wstring_view text, int limit,
		const IndexedBoundParser &parse_bound, std::wstring *error)
{
	size_t begin = text.find_first_not_of(L" \t");
	if (begin == std::wstring_view::npos) {
		*error = L"Empty IniParam index";
		return false;
	}

	size_t end = text.find_last_not_of(L" \t");
	std::wstring source(text.substr(begin, end - begin + 1));

	bound.node = parse_bound(source);
	if (!bound.node) {
		*error = L"Invalid IniParam index expression";
		return false;
	}

	float value;
	size_t length;

	if (!ParseFloatToken(source, value, length) || length != source.size())
		return true;

	bound.literal = CheckedIniParamIndex(value, limit);
	if (bound.literal < 0) {
		*error = L"IniParam index " + source + L" is out of range, valid indices are 0 to " +
			std::to_wstring(limit - 1);
		return false;
	}

	bound.node.reset();
	return true;
}

}

bool ParseIndexedIniParam(std::wstring_view target, size_t separator,
		const IndexedBoundParser &parse_bound, IndexedIniParam &param, std::wstring *error)
{
	size_t open = IndexedIniParamPrefixLength(target);
	size_t start = open + 1;
	size_t end = target.size() - 1;

	param.name.assign(target);
	if (open == COMPONENT_NAME_LENGTH) {
		param.component = core::IniParamComponent::FromChar(target[0]);
		if (param.component == core::IniParamComponent::Type::INVALID) {
			*error = L"Unknown IniParam component";
			return false;
		}
	}

	int limit = param.Limit(MAX_INI_PARAM_ROWS);

	if (separator == std::wstring_view::npos)
		return ParseBound(param.first, target.substr(start, end - start), limit, parse_bound, error);

	param.last.emplace();
	if (!ParseBound(param.first, target.substr(start, separator - start), limit, parse_bound, error) ||
		!ParseBound(*param.last, target.substr(separator + 1, end - separator - 1), limit, parse_bound, error))
		return false;

	if (param.last->literal >= 0 && param.first.literal > param.last->literal) {
		*error = L"Reversed IniParam range, the first index is greater than the last";
		return false;
	}

	return true;
}

bool ParseIndexedIniParamKey(std::wstring_view key, size_t open,
		const IndexedBoundParser &parse_bound, IndexedIniParam &param, std::wstring *error)
{
	size_t separator;
	size_t end = ScanIndexedIniParam(key, open, &separator);

	if (!end) {
		*error = L"Unterminated IniParam index";
		return false;
	}

	if (end != key.size()) {
		*error = L"Unexpected text after the IniParam index";
		return false;
	}

	return ParseIndexedIniParam(key, separator, parse_bound, param, error);
}

}
