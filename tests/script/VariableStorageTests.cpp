// Variable storage contracts: the name-validity matrix, the global find
// guards/miss/hit, the namespace shadowing rule, and the local scope lookup.
#include "../../Script/Variables/VariableStorage.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

int main()
{
	// valid_variable_name: leading $, second char a-z/_ only, rest a-z_0-9:
	EXPECT_FALSE(valid_variable_name(L""));
	EXPECT_FALSE(valid_variable_name(L"$"));
	EXPECT_FALSE(valid_variable_name(L"a")); // no leading $
	EXPECT_FALSE(valid_variable_name(L"$A")); // uppercase second char rejected
	EXPECT_FALSE(valid_variable_name(L"$1")); // digit second char rejected
	EXPECT_FALSE(valid_variable_name(L"$a-b")); // hyphen after position 2
	EXPECT_FALSE(valid_variable_name(L"$ab ")); // trailing space
	EXPECT_TRUE(valid_variable_name(L"$ab"));
	EXPECT_TRUE(valid_variable_name(L"$__x"));
	EXPECT_TRUE(valid_variable_name(L"$a0"));
	EXPECT_TRUE(valid_variable_name(L"$abc123"));

	// find_global_variable: ScriptVariable has no default ctor, so the
	// globals map is filled with insert():
	const std::wstring empty_ns;
	command_list_globals.insert({ L"$foo", ScriptVariable(L"$foo", 1.0f, VariableFlags::NONE) });

	ScriptVariable *target = nullptr;
	EXPECT_TRUE(find_global_variable(L"$foo", &empty_ns, &target));
	EXPECT_TRUE(target && target->fval == 1.0f);

	EXPECT_FALSE(find_global_variable(L"$missing", &empty_ns, &target));
	EXPECT_FALSE(find_global_variable(L"foo", &empty_ns, &target)); // no $
	EXPECT_FALSE(find_global_variable(L"$", &empty_ns, &target)); // len < 2

	// Namespace shadowing: get_namespaced_var_name_lower builds
	// "$\<ns>\<name-without-leading-$>" (the append skips the name's own
	// '$'). The namespaced key wins over the bare key:
	command_list_globals.insert({ L"$\\ns\\foo", ScriptVariable(L"$foo", 2.0f, VariableFlags::NONE) });
	const std::wstring ns = L"ns";
	EXPECT_TRUE(find_global_variable(L"$foo", &ns, &target));
	EXPECT_TRUE(target && target->fval == 2.0f);
	// A different namespace falls back to the bare key:
	const std::wstring other = L"other";
	EXPECT_TRUE(find_global_variable(L"$foo", &other, &target));
	EXPECT_TRUE(target && target->fval == 1.0f);

	// find_local_variable: the scope maps hold pointers. Production stores
	// addresses of externally-owned variables (CommandList.cpp:284 keeps
	// &static_vars elements); the scope never owns them. Mirror that with a
	// stack object so the test adds no allocation of its own:
	VariableScope scope;
	scope.emplace_front();
	const ScriptVariable local_var(L"$local", 5.0f, VariableFlags::NONE);
	scope.front()[L"$local"] = const_cast<ScriptVariable *>(&local_var);
	ScriptVariable *lvar = nullptr;
	EXPECT_TRUE(find_local_variable(L"$local", &scope, &lvar));
	EXPECT_TRUE(lvar && lvar->fval == 5.0f);
	EXPECT_FALSE(find_local_variable(L"$local", nullptr, &lvar)); // null scope
	EXPECT_FALSE(find_local_variable(L"local", &scope, &lvar)); // no $
	EXPECT_FALSE(find_local_variable(L"$local2", &scope, &lvar)); // miss

	return 0;
}
