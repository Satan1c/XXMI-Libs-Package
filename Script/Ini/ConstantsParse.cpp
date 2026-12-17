#include "ConstantsParse.h"
#include "IniSettings.h"
#include "../Host/IniHost.h"
#include "../../Core/Variables/VariableStorage.h"

#include <cwchar>
#include <iterator>

namespace xxmi {

using std::wstring;

static constexpr EnumName_t<const wchar_t *, VariableFlags> VariableFlagNames[] = {
	{L"global",  VariableFlags::GLOBAL},
	{L"persist", VariableFlags::PERSIST},
	{L"locked",  VariableFlags::LOCKED},

	{nullptr,       VariableFlags::INVALID} // End of list marker
};

// Stops parsing when it hits an unrecognised
// keyword and returns the position without throwing any errors. It also
// doesn't modify the option_string, allowing it to be used with C++ strings.
template <class T1, class T2>
static T2 parse_enum_option_string_prefix(EnumName_t<T1, T2> const *enum_names, T1 option_string, T1 *unrecognised)
{
	T1 ptr = option_string, cur;
	T2 ret = (T2)0;
	T2 tmp = T2::INVALID;
	size_t len;

	if (unrecognised)
		*unrecognised = nullptr;

	while (*ptr) {
		// Skip over whitespace:
		for (; *ptr == L' '; ptr++) {}

		// Mark start of current entry:
		cur = ptr;

		// Scan until the next whitespace or end of string:
		for (; *ptr && *ptr != L' '; ptr++) {}

		// Note word length:
		len = ptr - cur;

		// Advance pointer if not at end of string:
		if (*ptr)
			ptr++;

		// Lookup the value of the current entry:
		tmp = core::lookup_enum_val<T1, T2> (enum_names, cur, len, T2::INVALID);
		if (tmp != T2::INVALID) {
			ret |= tmp;
		} else {
			if (unrecognised)
				*unrecognised = cur;
			return ret;
		}
	}
	return ret;
}

ScriptVariable *RegisterGlobalVariable(const wstring &name, float fval, VariableFlags flags)
{
	auto inserted = command_list_globals.emplace(name, ScriptVariable{name, fval, flags});
	if (!inserted.second) {
		return nullptr;
	}

	if (flags & VariableFlags::PERSIST)
		persistent_variables.emplace_back(&inserted.first->second);

	wchar_t value[64];
	std::swprintf(value, std::size(value), L"%f", fval);
	LogIniSettingValue(L"global " + name, value);

	return &inserted.first->second;
}

void ParseConstantsSection(IniFloatInitializer parse_float)
{
	VariableFlags flags;
	IniSectionVector* section = nullptr;
	wstring* key, * val, name;
	const wchar_t* name_pos;
	const wstring* ini_namespace;

	// The naming on this one is historical - [Constants] used to define
	// iniParams that couldn't change, then later we allowed them to be
	// changed by key inputs and this became the initial state, and now
	// this is implemented as a command list run on immediate context
	// creation & config reload, which allows it to be used for any one
	// time initialisation.
	const auto &policy = host::GetIniHostPolicy();
	if (policy.log_info)
		policy.log_info(L"[Constants]\n");

	// We pass this section in two stages - the first pass is only looking
	// for global variable declarations, and the second pass is as any
	// other command list (with one extra flag to tell it not to warn about
	// the "global" keyword). The reason for this is so that a global
	// variable defined in an included config file can be set from the
	// [Constants] section in the main d3dx.ini or potentially another
	// config file (d3dx_user.ini?). This covers cases such as setting the
	// 3dvision2sbs mode, but still ensures that setting the variable will
	// throw an error if 3dvision2sbs.ini was not included.

	command_list_globals.clear();
	persistent_variables.clear();
	GetIniSection(&section, L"Constants");

	// Process Globals while Compacting the Vector in-place.
	//
	// Previously each Global was Removed with vector::erase(), which
	// Shifted every Following IniLine and therefore repeatedly Assigned
	// it's Four WStrings. Instead, move each Non-Global Entry down once and
	// Re:Size the Vector after the Pass.
	size_t write_index = 0;

	for (size_t read_index = 0; read_index < section->size(); ++read_index)
	{
		IniLine& entry = (*section)[read_index];

		key = &entry.first;
		val = &entry.second;
		ini_namespace = &entry.ini_namespace;

		// The Variable Name will either be in the Key if this Line
		// also includes an assignment, or in raw_line if it does not:
		if (!key->empty())
			name = *key;
		else
			name = entry.raw_line;

		// Convert Variable Name to Lower Case since Ini Files are
		// supposed to be Case Insensitive:
		for (wchar_t& c : name)
			c = xxmi::ascii_tolower(c);

		// Globals do not Support Pre/Post since they are Declarations
		// with Static Initialisers where Pre/Post doesn't make sense
		// (and [Constants] doesn't Support them as yet either)

		flags = parse_enum_option_string_prefix<const wchar_t*, VariableFlags>
			(VariableFlagNames, name.c_str(), &name_pos);

		if (!(flags & VariableFlags::GLOBAL))
		{
			// Keep Non-Global Entries in their Original Order.
			// Move instead of Copy so the WStrings are Transferred
			// without Allocating/Copying their Contents.
			if (write_index != read_index)
				(*section)[write_index] = std::move(entry);

			++write_index;
			continue;
		}

		name = name_pos;

		if (!xxmi::valid_variable_name(name)) {
			if (policy.warn)
				policy.warn(L"Illegal Global Variable Name: \"" + name + L"\"\n - [Constants] @ [" + *ini_namespace + L"]\n");
			continue;
		}

		if (!ini_namespace->empty())
			name = xxmi::get_namespaced_var_name_lower(name, ini_namespace);

		// Initialisation is Optional and Deferred until the Command List is Run.
		// If the Initialiser is Present and Simple.
		float fval = 0.0f;
		if (!val->empty())
		{
			if (!parse_float(L"Constants", key->c_str(), *val, fval, true, ini_namespace))
				continue;
		}

		if (!RegisterGlobalVariable(name, fval, flags)) {
			if (policy.warn)
				policy.warn(L"Redeclaration of " + name + L"\n - [Constants] @ [" + *ini_namespace + L"]\n");
			continue;
		}

		// Global Entries are Intentionally not Copied into the Compacted
		// Vector, so they will not be Processed during the Second Pass.
	}

	// Remove the Trailing Entries left behind by the Compacting Pass.
	section->erase(section->begin() + write_index, section->end());
}

}
