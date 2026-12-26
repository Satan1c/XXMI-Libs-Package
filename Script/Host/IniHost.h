#pragma once

#include "Script/Ini/IniDocument.h"
#include "Script/Commands/CommandRegistry.h"

#include <span>
#include <string_view>

namespace xxmi {

// The value-kind names used in settings diagnostics,
// moved from the legacy graphics-side IniHandler.h so the portable host can format warnings.
template <typename T>
struct IniValueTypeName {
	static constexpr const wchar_t *value = L"value";
};

template <>
struct IniValueTypeName<float> {
	static constexpr const wchar_t *value = L"floating-point";
};

template <>
struct IniValueTypeName<int> {
	static constexpr const wchar_t *value = L"integer";
};

template <>
struct IniValueTypeName<bool> {
	static constexpr const wchar_t *value = L"boolean";
};

namespace host {

// Graphics-agnostic INI host:
// the command-list parser dispatch and the settings getters,
// extracted from the legacy graphics-side IniHandler.
// Operates on IniSections/ScriptProgram only - no D3D, no globals.

// Dispatches one INI line through the command parser table in order.
// The host (backend) supplies its parser table, the IniParsePolicy pattern.
bool ParseCommandListLine(const IniCommandLine &line,
		std::span<const CommandParser> parsers);

// The backend supplies the expression dialect and diagnostics the settings getters need,
// the IniParsePolicy pattern.
// Without an evaluator only whole-string numeric literals are recognised,
// failures stay silent and nothing is logged; with one,
// values that fail literal parsing are evaluated as expressions and reported through the callbacks.
// Every member is optional; the default policy leaves the getters literal-only.
struct IniHostPolicy {
	// Statically evaluates one value in the section's namespace with the backend's expression parser.
	// `value` is the lower-cased text for bool
	// (the keywords are handled by the host and never reach here) and the raw text for int/float;
	// `raw` is always the raw text,
	// used for the diagnostics the backend formats itself.
	// On success returns true and sets `out` to the raw evaluated float;
	// the host applies the per-type conversion (saturating int,
	// NaN-as-false bool, IEEE-preserving float). On failure returns false;
	// `warned` says whether the backend already emitted its own diagnostic,
	// and when it did not the host formats one from `parsed`
	// (true when the text parsed but could not be evaluated statically) and `type_name`.
	bool (*evaluate_expression)(const wchar_t *section, const wchar_t *key,
			const std::wstring &value, const std::wstring &raw,
			const wchar_t *type_name, bool warn,
			bool &warned, bool &parsed, float &out);
	// One preformatted warning or debug line per malformed,
	// empty or missing value.
	void (*warn)(const std::wstring &);
	void (*log_debug)(const std::wstring &);
	// "  key=value" lines for values that were found and converted.
	void (*log_int)(const wchar_t *key, int value);
	void (*log_bool)(const wchar_t *key, bool value);
	void (*log_float)(const wchar_t *key, float value);
	// The namespace a section resolves to; nullptr means the empty one.
	// Used for the diagnostics that name the section's namespace.
	const std::wstring *(*section_namespace)(const wchar_t *section);
	// One preformatted "  key=value" line per setting the readers in
	// Script/Ini/IniSettings.h found and converted.
	void (*log_info)(const std::wstring &);
	// Ends the process on a reader misuse the legacy code treated as fatal.
	void (*fatal)();
	// The narrow values are UTF-8: the log writes them byte for byte, whereas warnings decode them.
	void (*log_narrow_setting)(std::wstring_view key, const std::string &value);
	void (*warn_narrow_value)(const std::wstring &prefix, const std::string &value, const std::wstring &suffix);
};

void SetIniHostPolicy(const IniHostPolicy &policy);
const IniHostPolicy &GetIniHostPolicy();

// Settings accessors over the loaded sections.
// `sections` is owned by the host caller;
// GetIniSection reports whether the section exists.
bool GetIniSection(IniSections &sections, IniSectionVector **key_vals,
		std::wstring_view section);
// Reads the values that GetIniBool takes without evaluating them: 1/true/on/yes and 0/false/off/no.
bool TryParseBoolKeyword(const std::wstring &value, bool &out);
int GetIniInt(const IniSections &sections, std::wstring_view section,
		std::wstring_view key, int def, bool *found, bool warn = true);
bool GetIniBool(const IniSections &sections, std::wstring_view section,
		std::wstring_view key, bool def, bool *found, bool warn = true);
float GetIniFloat(const IniSections &sections, std::wstring_view section,
		std::wstring_view key, float def, bool *found);

}
}
