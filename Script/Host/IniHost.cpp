#include "IniHost.h"

#include "../Expressions/ExpressionParser.h"

#include <cmath>
#include <climits>
#include <cwctype>
#include <string>

namespace xxmi {
namespace host {

bool ParseCommandListLine(const IniCommandLine &line, std::span<const CommandParser> parsers)
{
	// Parsers are tried in registration order; INI command syntax can overlap.
	return ParseScriptCommand(line, parsers);
}

namespace {

// Mirrors GetIniWstring (IniHandler.cpp:792): case-insensitive kv_map
// lookup, nullptr when the section or key is absent.
const std::wstring *find_value(const IniSections &sections, const wchar_t *section,
		const wchar_t *key)
{
	auto section_it = sections.find(section);
	if (section_it == sections.end())
		return nullptr;

	auto value_it = section_it->second.kv_map.find(key);
	if (value_it == section_it->second.kv_map.end())
		return nullptr;

	return &value_it->second;
}

}

bool GetIniSection(IniSections &sections, IniSectionVector **key_vals,
		const wchar_t *section)
{
	static IniSectionVector empty_section_vector;

	auto section_it = sections.find(section);

	if (section_it == sections.end()) {
		// Same contract as _GetIniSection (IniHandler.cpp:623): a missing
		// section yields an empty vector, not a failure.
		if (key_vals)
			*key_vals = &empty_section_vector;
		return false;
	}

	if (key_vals)
		*key_vals = &section_it->second.kv_vec;

	return true;
}

int GetIniInt(IniSections &sections, const wchar_t *section, const wchar_t *key,
		int def, bool *found, bool warn)
{
	// Logging is not portable here; warn is part of the IniHandler signature.
	(void)warn;

	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val || val->empty())
		return def;

	// Real ParseIntValue (IniHandler.cpp:960-965) tries
	// TryParseIntLiteral first - it saturates overflow to INT_MIN/INT_MAX
	// internally (ExpressionParser.cpp:279-300) - then falls back to the
	// ini expression parser with ConvertExpressionToInt (NaN -> 0,
	// saturate out-of-range; IniHandler.cpp:945-958). ExpressionParser is
	// graphics-agnostic, so both halves are portable. ParseIniExpression
	// (D3D-bound) is NOT available here; the fallback below reproduces
	// TryParseFloatLiteral + ConvertExpressionToFloat semantics. If exact
	// parity with expression-valued settings is required, the fallback
	// parser must be injectable (IniParsePolicy pattern), not hardcoded.
	int literal{};
	if (TryParseIntLiteral(*val, literal)) {
		if (found)
			*found = true;
		return literal;
	}

	float expr{};
	if (!TryParseFloatLiteral(*val, expr))
		return def;

	int out{};
	if (std::isnan(expr))
		out = 0;
	else if (expr <= static_cast<float>(INT_MIN))
		out = INT_MIN;
	else if (expr >= static_cast<float>(INT_MAX))
		out = INT_MAX;
	else
		out = static_cast<int>(expr);

	if (found)
		*found = true;
	return out;
}

bool GetIniBool(IniSections &sections, const wchar_t *section, const wchar_t *key,
		bool def, bool *found, bool warn)
{
	// Logging is not portable here; warn is part of the IniHandler signature.
	(void)warn;

	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val || val->empty())
		return def;

	// Same semantics as ParseBoolValue (IniHandler.cpp:985): normalize to
	// lower case, then 1/true/on/yes are true, 0/false/off/no are false,
	// anything else is a numeric expression (non-zero and not NaN = true).
	std::wstring normalized = *val;
	for (auto &c : normalized)
		c = static_cast<wchar_t>(std::towlower(c));

	if (normalized == L"1" || normalized == L"true" || normalized == L"on"
			|| normalized == L"yes") {
		if (found)
			*found = true;
		return true;
	}
	if (normalized == L"0" || normalized == L"false" || normalized == L"off"
			|| normalized == L"no") {
		if (found)
			*found = true;
		return false;
	}

	float expr{};
	if (!TryParseFloatLiteral(normalized, expr))
		return def;

	// ConvertExpressionToBool (IniHandler.cpp:978-983): NaN is false;
	// all other non-zero values (including +/-infinity) are true.
	const bool result = !std::isnan(expr) && expr != 0.0f;
	if (found)
		*found = true;
	return result;
}

float GetIniFloat(IniSections &sections, const wchar_t *section, const wchar_t *key,
		float def, bool *found)
{
	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val || val->empty())
		return def;

	// Same semantics as ParseFloatValue (IniHandler.cpp:927): preserve the
	// evaluated IEEE-754 value, including NaN and infinities.
	float result{};
	if (!TryParseFloatLiteral(*val, result))
		return def;

	if (found)
		*found = true;
	return result;
}

}
}
