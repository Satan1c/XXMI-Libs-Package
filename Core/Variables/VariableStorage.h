#pragma once

#include <forward_list>
#include <map>
#include <unordered_map>
#include <vector>

#include "ScriptVariable.h"

namespace xxmi {

typedef std::unordered_map<std::wstring, ScriptVariable> ScriptVariables;
extern ScriptVariables command_list_globals;
extern std::vector<ScriptVariable*> persistent_variables;
extern std::map<std::wstring, float> unknown_variables;

// A persistent setting no section declares: kept so saving the settings does not drop it.
void RegisterUnknownSetting(const wchar_t *name, float value);

// The scope object is used to declare local variables in a command list. The
// multiple levels are to isolate variables declared inside if blocks from
// being accessed in a parent or sibling scope, while allowing variables
// declared in a parent scope to be used in an if block. This scope object is
// only used during command list parsing - once allocated the commands and
// operands referencing these variables will point directly to the variable
// objects to avoid slow lookups at runtime, and the scope object will be
// cleared to save memory (with some refactoring we could potentially even
// remove it from the CommandList class altogether).
typedef std::forward_list<std::unordered_map<std::wstring, ScriptVariable*>> VariableScope;

int find_local_variable(const std::wstring &name, VariableScope *scope, ScriptVariable **var);

constexpr wchar_t ascii_tolower(const wchar_t c)
{
	return c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c;
}

std::wstring get_namespaced_var_name_lower(const std::wstring &low_name, const std::wstring *ini_namespace);
bool valid_variable_name(const std::wstring &name);
bool find_global_variable(const std::wstring &name, const std::wstring *ini_namespace, ScriptVariable **target);

}
