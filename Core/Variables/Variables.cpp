#include "Core/Variables/Variables.h"
#include <algorithm>
#include <cstddef>
#include <cwctype>

namespace xxmi {

void ScriptVariable::CopyStateFrom(const ScriptVariable &src)
{
	fval = src.fval;
	flags = src.flags;
}

}

namespace xxmi {

ScriptVariables command_list_globals;
std::vector<ScriptVariable*> persistent_variables;
std::map<std::wstring, float> unknown_variables;

void RegisterUnknownSetting(const wchar_t *name, const float value)
{
	unknown_variables[name] = value;
}

int find_local_variable(const std::wstring &name, VariableScope *scope, ScriptVariable **var)
{
	if (!scope)
		return false;

	if (name.length() < 2 || name[0] != L'$')
		return false;

	for (VariableScope::iterator it = scope->begin(); it != scope->end(); ++it) {
		const auto match = it->find(name);
		if (match != it->end()) {
			*var = match->second;
			return true;
		}
	}

	return false;
}

std::wstring get_namespaced_var_name_lower(const std::wstring& low_name, const std::wstring* ini_namespace)
{
	std::wstring ret = L"$\\" + *ini_namespace + L'\\';
	const auto namespace_begin = ret.begin() + 2;  // Skip "$\\"
	std::transform(namespace_begin, namespace_begin + static_cast<std::ptrdiff_t>(ini_namespace->size()), namespace_begin, towlower);
	ret.append(low_name, 1, std::wstring::npos);
	return ret;
}

bool valid_variable_name(const std::wstring &name)
{
	if (name.length() < 2)
		return false;

	// Variable names begin with a $
	if (name[0] != L'$')
		return false;

	// First character must be a letter or underscore ($1, $2, etc reserved for future arguments):
	if ((name[1] < L'a' || name[1] > L'z') && name[1] != L'_')
		return false;

	// Subsequent characters must be in this list:
	return name.find_first_not_of(L"abcdefghijklmnopqrstuvwxyz_0123456789", 2) == std::wstring::npos;
}

bool find_global_variable(const std::wstring &name, const std::wstring *ini_namespace, ScriptVariable **target)
{
	auto var = command_list_globals.end();

	if (name.length() < 2 || name[0] != L'$')
		return false;

	// We need value in lower case so our keys will be consistent in the unordered_map.
	// ParseCommandList will have already done this,
	// but the Key/Preset parsing code will not have, and rather than require it to we do it here:
	std::wstring low_name(name);

	for (wchar_t& c : low_name)
		c = ascii_tolower(c);

	if (!ini_namespace->empty())
		var = command_list_globals.find(get_namespaced_var_name_lower(low_name, ini_namespace));

	if (var == command_list_globals.end())
		var = command_list_globals.find(low_name);

	if (var == command_list_globals.end())
		return false;

	*target = &var->second;
	return true;
}


}
