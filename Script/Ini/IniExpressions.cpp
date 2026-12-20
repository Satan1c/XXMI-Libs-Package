#include "Script/Ini/IniIncludes.h"

#include "Script/Commands/CommandParsers.h"
#include "Script/Expressions/ExpressionParser.h"

#include <algorithm>
#include <cwctype>

namespace xxmi {

using std::wstring;

static wstring NormalizeString(const wstring &value)
{
	wstring normalized = value;
	std::transform(normalized.begin(), normalized.end(), normalized.begin(), ::towlower);
	return normalized;
}

bool CheckIncludeCondition(ParseEnvironment &environment, const wstring &value, const wstring &ini_namespace,
		void (*log_info)(const wstring &), void (*warn)(const wstring &))
{
	float result;
	const auto condition = ParseCommandExpression(environment, NormalizeString(value), &ini_namespace, nullptr);

	if (!condition) {
		warn(L"Unable to parse include condition: " + value + L"\n - [" + ini_namespace + L"]\n");
		return false;
	}

	if (!condition->static_evaluate(&result)) {
		warn(L"Include condition could not be statically evaluated: " + value + L"\n - [" + ini_namespace + L"]\n");
		return false;
	}

	if (!result)
		log_info(L"        condition = false, skipping \"" + ini_namespace + L"\"\n");

	return !!result;
}

bool EvaluateIniExpression(ParseEnvironment &environment, const wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const wstring &value, const wstring &raw,
		const wchar_t *type_name, const bool warn, bool &warned, bool &parsed, float &out,
		void (*warning)(const wstring &))
{
	const auto expression = ParseCommandExpression(environment, value, &ini_namespace, nullptr);
	if (!expression) {
		warned = warn;
		if (warn) {
			warning(wstring(L"Unable to parse ") + type_name + L" expression for \"" + key + L"\": \"" + raw
				+ L"\"\n - [" + section + L"] @ [" + ini_namespace + L"]\n");
		}
		parsed = false;
		return false;
	}

	float expression_value;
	if (!expression->static_evaluate(&expression_value, true)) {
		warned = warn;
		if (warn) {
			warning(wstring(type_name) + L" expression for \"" + key + L"\" cannot be statically evaluated: \"" + raw
				+ L"\"\n - [" + section + L"] @ [" + ini_namespace + L"]\n");
		}
		parsed = false;
		return false;
	}

	parsed = true;
	out = expression_value;
	return true;
}

bool ParseIniFloat(ParseEnvironment &environment, const wstring &ini_namespace,
		const wchar_t *section, const wchar_t *key, const wstring &value, float &out, const bool warn,
		void (*warning)(const wstring &))
{
	if (TryParseFloatLiteral(value, out))
		return true;

	bool warned = false, parsed = false;
	const wstring normalized = NormalizeString(value);

	// Preserve the evaluated IEEE-754 value, including NaN and ±infinity.
	return EvaluateIniExpression(environment, ini_namespace, section, key, normalized, value,
		L"floating-point", warn, warned, parsed, out, warning);
}

}
