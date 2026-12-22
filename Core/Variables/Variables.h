#pragma once

#include <string>
#include <utility>
#include "Common/util_min.h"
#include <forward_list>
#include <map>
#include <unordered_map>
#include <vector>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace xxmi {

enum class VariableFlags {
	NONE            = 0,
	GLOBAL          = 0x00000001,
	PERSIST         = 0x00000002,
	LOCKED          = 0x00000004,
	INVALID         = static_cast<signed>(0xffffffff),
};
SENSIBLE_ENUM(VariableFlags);
class ScriptVariable {
public:
	std::wstring name;
	// TODO: Additional types, such as hash
	float fval;
	VariableFlags flags;

	ScriptVariable(std::wstring name, const float fval, const VariableFlags flags) :
		name(std::move(name)), fval(fval), flags(flags)
	{}

	void CopyStateFrom(const ScriptVariable &src);
};

}

namespace xxmi {

typedef std::unordered_map<std::wstring, ScriptVariable> ScriptVariables;
extern ScriptVariables command_list_globals;
extern std::vector<ScriptVariable*> persistent_variables;
extern std::map<std::wstring, float> unknown_variables;

// A persistent setting no section declares: kept so saving the settings does not drop it.
void RegisterUnknownSetting(const wchar_t *name, float value);

// The scope object is used to declare local variables in a command list.
// The multiple levels are to isolate variables declared inside if blocks from being accessed in a parent or sibling scope,
// while allowing variables declared in a parent scope to be used in an if block.
// This scope object is only used during command list parsing - once allocated the commands and operands referencing these variables will point directly to the variable objects to avoid slow lookups at runtime,
// and the scope object will be cleared to save memory
// (with some refactoring we could potentially even remove it from the CommandList class altogether).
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

// The pure parts of binding a variable pool as a typed shader buffer:
// the value shape the ini parser accepts, the size the buffer may have,
// and the float-per-element snapshot that is uploaded.


namespace xxmi::core {

// The ini parser has already lowercased the value, so this matches `$PoolFoo` too.
inline constexpr std::wstring_view POOL_BINDING_PREFIX = L"$pool";

// `$PoolFoo` binds the whole pool; `$PoolFoo[0]` is a single variable and not a binding.
inline bool IsPoolBindingValue(const std::wstring_view value)
{
	return value.starts_with(POOL_BINDING_PREFIX) && value.find(L'[') == std::wstring_view::npos;
}

// The buffer byte width is a UINT, so it has to fit once multiplied by the float size.
inline bool IsValidPoolBufferSize(const size_t pool_size)
{
	return pool_size && pool_size <= UINT32_MAX / sizeof(float);
}

// value_at(i) supplies the value of element i, already resolved to the pool default when unset.
template <typename ValueAt>
bool SnapshotPoolValues(const size_t pool_size, const ValueAt value_at, std::vector<float> &values)
{
	if (!IsValidPoolBufferSize(pool_size))
		return false;

	values.resize(pool_size);

	for (size_t i = 0; i < values.size(); ++i)
		values[i] = value_at(i);

	return true;
}

}
