#include "VariableStorage.h"

namespace xxmi {

ScriptVariables command_list_globals;
std::vector<ScriptVariable*> persistent_variables;
std::map<std::wstring, float> unknown_variables;

int find_local_variable(const std::wstring &name, VariableScope *scope, ScriptVariable **var)
{
	VariableScope::iterator it;

	if (!scope)
		return false;

	if (name.length() < 2 || name[0] != L'$')
		return false;

	for (it = scope->begin(); it != scope->end(); it++) {
		auto match = it->find(name);
		if (match != it->end()) {
			*var = match->second;
			return true;
		}
	}

	return false;
}

}
