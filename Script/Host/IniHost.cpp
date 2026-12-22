#include "Script/Host/IniHost.h"

#include "Script/Commands/ParseEnvironment.h"
#include "Script/Expressions/ExpressionParser.h"

#include <cmath>
#include <climits>
#include <cwctype>
#include <string>
#include <string_view>

namespace xxmi::host {

namespace {

// Lets warnings raised below a command parser name the line, and clears it again so none outlives its line.
class ParsedLineScope {
public:
	explicit ParsedLineScope(const IniCommandLine &line) : m_environment(line.environment)
	{
		if (m_environment)
			m_environment->SetLine(line.section, line.raw);
	}

	~ParsedLineScope()
	{
		if (m_environment)
			m_environment->SetLine(nullptr, nullptr);
	}

	ParsedLineScope(const ParsedLineScope &) = delete;
	ParsedLineScope &operator=(const ParsedLineScope &) = delete;

private:
	ParseEnvironment *const m_environment;
};

}

bool ParseCommandListLine(const IniCommandLine &line, const std::span<const CommandParser> parsers)
{
	const ParsedLineScope scope(line);

	// Parsers are tried in registration order; INI command syntax can overlap.
	return ParseScriptCommand(line, parsers);
}

namespace {

// The IniParsePolicy pattern:
// one registration at host init supplies the backend-specific expression evaluator and diagnostics.
// The default leaves the getters literal-only,
// with failures silent and nothing logged.
IniHostPolicy ini_host_policy;

// Case-insensitive kv_map lookup, nullptr when the section or key is absent.
const std::wstring *find_value(const IniSections &sections,
		const std::wstring_view section, const std::wstring_view key)
{
	const auto section_it = sections.find(section);
	if (section_it == sections.end())
		return nullptr;

	const auto value_it = section_it->second.kv_map.find(key);
	if (value_it == section_it->second.kv_map.end())
		return nullptr;

	return &value_it->second;
}

const std::wstring &resolve_section_namespace(const wchar_t *section)
{
	static const std::wstring empty;

	if (!ini_host_policy.section_namespace)
		return empty;

	const std::wstring *resolved = ini_host_policy.section_namespace(section);
	return resolved ? *resolved : empty;
}

// Expression parsing is case-insensitive,
// so the legacy parser hands the evaluator lower-cased text
// (ParseIniExpression's normalize step).
std::wstring normalize_expression(const std::wstring &value)
{
	std::wstring normalized = value;
	for (auto &c : normalized)
		c = static_cast<wchar_t>(std::towlower(c));

	return normalized;
}

void warn(const std::wstring &message)
{
	if (ini_host_policy.warn)
		ini_host_policy.warn(message);
}

// The legacy GetIniValue empty-value diagnostic, byte for byte:
// "Unable to parse <type> value for \"key\" from empty string\n - [section] @ [namespace]\n".
void warn_empty_value(const wchar_t *type_name, const std::wstring_view key,
		const std::wstring_view section)
{
	const std::wstring section_copy(section);

	warn(std::wstring(L"Unable to parse ") + type_name
		+ L" value for \"" + std::wstring(key) + L"\" from empty string\n - ["
		+ section_copy + L"] @ [" + resolve_section_namespace(section_copy.c_str())
		+ L"]\n");
}

// The legacy expression-failure diagnostic the host formats when the backend stayed silent:
// "Unable to parse <type> expression..." for a parse failure and "<type> expression ...
// cannot be statically evaluated" for a value that parsed but failed to evaluate,
// same as the legacy ParseIniExpression hand-off,
// with the value shown in its raw form.
void warn_expression_failure(const bool parsed, const wchar_t *type_name,
		const std::wstring_view key, const std::wstring &value,
		const std::wstring_view section)
{
	const std::wstring section_copy(section);
	std::wstring message;

	if (parsed)
		message = std::wstring(type_name) + L" expression for \"" + std::wstring(key)
			+ L"\" cannot be statically evaluated: \"" + value + L"\"\n - ["
			+ section_copy + L"] @ ["
			+ resolve_section_namespace(section_copy.c_str()) + L"]\n";
	else
		message = std::wstring(L"Unable to parse ") + type_name
			+ L" expression for \"" + std::wstring(key) + L"\": \"" + value
			+ L"\"\n - [" + section_copy + L"] @ ["
			+ resolve_section_namespace(section_copy.c_str()) + L"]\n";

	warn(message);
}

// Converts an evaluated expression to the requested type.
// Same semantics as the legacy converters:
// int saturates out-of-range and maps NaN to zero,
// bool treats NaN as false and every other non-zero
// (including +/-infinity) as true,
// float preserves the IEEE-754 value including NaN and infinities.
bool convert_expression_to_int(const float expr, int &out) noexcept
{
	if (std::isnan(expr))
		out = 0;
	else if (expr <= static_cast<float>(INT_MIN))
		out = INT_MIN;
	else if (expr >= static_cast<float>(INT_MAX))
		out = INT_MAX;
	else
		out = static_cast<int>(expr);

	return true;
}

bool convert_expression_to_bool(const float expr, bool &out) noexcept
{
	out = !std::isnan(expr) && expr != 0.0f;
	return true;
}

bool convert_expression_to_float(const float expr, float &out) noexcept
{
	out = expr;
	return true;
}

// Resolves one value to its numeric form: whole-string literal first,
// then the injected expression evaluator.
// Mirrors the legacy GetIniValue/ Parse<Type>Value chain:
// `value` is the raw text (shown in diagnostics),
// `normalized` is what the evaluator receives
// (the legacy ParseBoolValue hands the expression parser lower-cased text),
// and `parse_literal` applies the type's own literal grammar
// (the legacy ParseIntValue rejects decimal points outright,
// so it gets the base-10 saturating parser while the others get the float one).
// On failure returns false and leaves `result` untouched.
template <typename T, typename ParseLiteral, typename Convert, typename Log>
bool parse_ini_value(const std::wstring_view section, const std::wstring_view key,
		const std::wstring &value, const std::wstring &normalized,
		const bool warn_on_failure, ParseLiteral &&parse_literal,
		Convert &&convert, Log &&log, T &result)
{
	const wchar_t *type_name = IniValueTypeName<T>::value;

	if (parse_literal(value, result)) {
		log(key, result);
		return true;
	}

	if (!ini_host_policy.evaluate_expression)
		return false;

	bool warned = false;
	bool parsed = false;
	float evaluated{};

	// The policy boundary takes const wchar_t*, so the views need NUL-terminated copies.
	const std::wstring section_copy(section);
	const std::wstring key_copy(key);

	if (!ini_host_policy.evaluate_expression(section_copy.c_str(),
			key_copy.c_str(), normalized,
			value, type_name, warn_on_failure, warned, parsed,
			evaluated)) {
		if (warn_on_failure && !warned)
			warn_expression_failure(parsed, type_name, key, value, section);
		return false;
	}

	if (!convert(evaluated, result))
		return false;

	log(key, result);
	return true;
}

}

void SetIniHostPolicy(const IniHostPolicy &policy)
{
	ini_host_policy = policy;
}

const IniHostPolicy &GetIniHostPolicy()
{
	return ini_host_policy;
}

bool GetIniSection(IniSections &sections, IniSectionVector **key_vals,
		const std::wstring_view section)
{
	static IniSectionVector empty_section_vector;

	const auto section_it = sections.find(section);

	if (section_it == sections.end()) {
		// Same contract as _GetIniSection (IniHandler.cpp:623):
		// a missing section yields an empty vector, not a failure,
		// but the host gets to log the miss the way the legacy code did.
		if (ini_host_policy.log_debug) {
			std::wstring message = L"WARNING: GetIniSection() called on a section not in the ini_sections map: ";
			message += std::wstring(section);
			message += L'\n';
			ini_host_policy.log_debug(message);
		}

		if (key_vals)
			*key_vals = &empty_section_vector;
		return false;
	}

	if (key_vals)
		*key_vals = &section_it->second.kv_vec;

	return true;
}

int GetIniInt(const IniSections &sections, const std::wstring_view section,
		const std::wstring_view key, const int def, bool *found, const bool warn)
{
	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val)
		return def;

	if (val->empty()) {
		if (warn)
			warn_empty_value(IniValueTypeName<int>::value, key, section);
		return def;
	}

	int result{};
	// The legacy ParseIntValue rejects decimal points outright,
	// so the base-10 saturating literal parser goes first, matching it.
	const bool ok = parse_ini_value(section, key, *val,
			normalize_expression(*val), warn,
			TryParseIntLiteral,
			convert_expression_to_int,
			[](const std::wstring_view k, const int v) {
				if (ini_host_policy.log_int)
					ini_host_policy.log_int(std::wstring(k).c_str(), v);
			},
			result);

	if (!ok)
		return def;

	if (found)
		*found = true;
	return result;
}

bool GetIniBool(const IniSections &sections, const std::wstring_view section,
		const std::wstring_view key, const bool def, bool *found, const bool warn)
{
	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val)
		return def;

	if (val->empty()) {
		if (warn)
			warn_empty_value(IniValueTypeName<bool>::value, key, section);
		return def;
	}

	// Same semantics as ParseBoolValue (IniHandler.cpp:985):
	// normalize to lower case, then 1/true/on/yes are true,
	// 0/false/off/no are false, anything else is a numeric expression
	// (non-zero and not NaN = true).
	const std::wstring normalized = normalize_expression(*val);

	if (normalized == L"1" || normalized == L"true" || normalized == L"on"
			|| normalized == L"yes") {
		if (ini_host_policy.log_bool)
			ini_host_policy.log_bool(std::wstring(key).c_str(), true);
		if (found)
			*found = true;
		return true;
	}
	if (normalized == L"0" || normalized == L"false" || normalized == L"off"
			|| normalized == L"no") {
		if (ini_host_policy.log_bool)
			ini_host_policy.log_bool(std::wstring(key).c_str(), false);
		if (found)
			*found = true;
		return false;
	}

	bool result{};
	// The legacy ParseBoolValue tries no literal form:
	// after the keyword shortcuts above,
	// the text goes straight to the expression parser, lower-cased
	// (legacy hands it normalize=false since the text is already normalized).
	const bool ok = parse_ini_value(section, key, normalized, normalized,
			warn,
			[](const std::wstring &, bool &) {
				return false;
			},
			convert_expression_to_bool,
			[](const std::wstring_view k, const bool v) {
				if (ini_host_policy.log_bool)
					ini_host_policy.log_bool(std::wstring(k).c_str(), v);
			},
			result);

	if (!ok)
		return def;

	if (found)
		*found = true;
	return result;
}

float GetIniFloat(const IniSections &sections, const std::wstring_view section,
		const std::wstring_view key, const float def, bool *found)
{
	if (found)
		*found = false;

	const std::wstring *val = find_value(sections, section, key);
	if (!val)
		return def;

	if (val->empty()) {
		warn_empty_value(IniValueTypeName<float>::value, key, section);
		return def;
	}

	// Same semantics as ParseFloatValue (IniHandler.cpp:927):
	// preserve the evaluated IEEE-754 value, including NaN and infinities.
	// The float literal grammar goes first, then the evaluator.
	float result{};
	const bool ok = parse_ini_value(section, key, *val,
			normalize_expression(*val), true,
			TryParseFloatLiteral,
			convert_expression_to_float,
			[](const std::wstring_view k, const float v) {
				if (ini_host_policy.log_float)
					ini_host_policy.log_float(std::wstring(k).c_str(), v);
			},
			result);

	if (!ok)
		return def;

	if (found)
		*found = true;
	return result;
}

}
