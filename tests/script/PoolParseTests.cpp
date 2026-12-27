#include "Core/State/CoreState.h"
#include "Core/Variables/Variables.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

bool ParseTarget(RecordingParseEnvironment &env, const std::wstring &text, ParsedResourceTarget *out)
{
	return ParseResourceTarget(text.c_str(), false, &ini_namespace, nullptr, true, true, env, out);
}

// Parses both sides of "<dst> = <value>" the way the directive does, then builds the pool copy.
bool ParseCopyLine(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst_text,
		const std::wstring &value)
{
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;

	if (!ParseTarget(env, dst_text, &dst))
		return false;
	if (!ParseResourceCopySource(section, dst_text.c_str(), value, &ini_namespace, nullptr, env, &src, &options))
		return false;

	return ParsePoolCopyOperation(section, &ini_namespace, std::move(dst), std::move(src), options, env, factory) != nullptr;
}

bool ParseVariableLine(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &key,
		const std::wstring &value, const std::wstring &name_space = ini_namespace)
{
	ParsedResourceTarget dst;
	ParseTarget(env, key, &dst);

	return ParsePoolVariableOperation(section, key.c_str(), value, &name_space, nullptr, nullptr, std::move(dst), env,
			factory) != nullptr;
}

bool ParseCompoundLine(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &target,
		const std::wstring &op, const std::wstring &rhs, const std::wstring &name_space = ini_namespace)
{
	CompoundAssignment compound;
	compound.target = target;
	compound.op = op;
	compound.line = target + L" " + op + L"= " + rhs;

	return ParseCompoundPoolVariable(section, compound, rhs, &name_space, nullptr, env, factory) != nullptr;
}

void AddPools(RecordingParseEnvironment &env)
{
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.pools[L"poolbar"].name = L"PoolBar";
}

}

static void TestPoolReferenceAndNull()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);

	EXPECT_TRUE(ParseCopyLine(env, factory, L"poolbar", L"poolfoo"));
	EXPECT_EQ(factory.pool_copies.size(), 1u);
	EXPECT_TRUE(factory.pool_copies[0].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(factory.pool_copies[0].src.pool == &env.pools[L"poolfoo"]);
	EXPECT_TRUE(factory.pool_copies[0].dst.pool == &env.pools[L"poolbar"]);

	EXPECT_TRUE(ParseCopyLine(env, factory, L"poolbar", L"null"));
	EXPECT_EQ(factory.pool_copies.size(), 2u);
	EXPECT_TRUE(factory.pool_copies[1].src.spec.type == ResourceCopyTargetType::EMPTY);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPoolReferenceLinksFlags()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);

	EXPECT_TRUE(ParseCopyLine(env, factory, L"poolbar", L"ref poolfoo"));
	EXPECT_EQ(env.propagated_pools.size(), 1u);
	EXPECT_TRUE(env.propagated_pools[0] == L"PoolFoo");
	EXPECT_EQ(env.deferred_flags.size(), 1u);
	EXPECT_TRUE(env.deferred_flags[0].src == &env.pool_template);
}

static void TestDeepPoolCopyWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);

	EXPECT_TRUE(!ParseCopyLine(env, factory, L"poolbar", L"copy poolfoo"));
	EXPECT_TRUE(factory.pool_copies.empty());
	EXPECT_TRUE(env.propagated_pools.empty());
	EXPECT_TRUE(env.deferred_flags.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
			== L"Cannot copy `PoolFoo` to `PoolBar` (deep `copy` is not supported)\n - [CommandListTest] @[mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
}

static void TestPoolCopyRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	env.resources[L"resourcefoo"];

	EXPECT_TRUE(!ParseCopyLine(env, factory, L"poolbar", L"resourcefoo"));
	EXPECT_TRUE(!ParseCopyLine(env, factory, L"poolbar", L"poolmissing"));
	EXPECT_TRUE(!ParseCopyLine(env, factory, L"poolmissing", L"poolfoo"));

	env.pool_has_template = false;
	EXPECT_TRUE(!ParseCopyLine(env, factory, L"poolbar", L"poolfoo"));
	EXPECT_TRUE(factory.pool_copies.empty());
	EXPECT_TRUE(env.deferred_flags.empty());
}

static void TestPoolVariableOperation()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = L"user";

	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[$i]", L"1 + 2"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(EvaluateParsed(*factory.pool_variable_operations[0].expression), 3.0f);
	EXPECT_TRUE(factory.pool_variable_operations[0].dst.pool == &env.pools[L"poolfoo"]);

	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolfoo[$i]", L""));
	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolfoo[$i]", L"bad"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
}

// "null" on a pool variable stores the pool's default, so it reaches the factory without an expression.
static void TestPoolVariableNull()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = L"user";

	for (const wchar_t *target : { L"$poolfoo[$i]", L"$poolfoo[$a:$b]" }) {
		factory.pool_variable_operations.clear();
		EXPECT_TRUE(ParseVariableLine(env, factory, target, L"null"));
		EXPECT_EQ(factory.pool_variable_operations.size(), 1u);

		const PoolVariableSpec &reset = factory.pool_variable_operations[0];
		EXPECT_TRUE(reset.dst.pool == &env.pools[L"poolfoo"]);
		EXPECT_TRUE(reset.expression == nullptr);
		EXPECT_TRUE(reset.src.pool == nullptr);
	}

	EXPECT_TRUE(env.warnings.empty());
}

// A range on a pool variable is a fill of the range, or a copy of another range.
static void TestPoolVariableRange()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = L"user";

	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[$a:$b]", L"1"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 1u);

	const PoolVariableSpec &fill = factory.pool_variable_operations[0];
	EXPECT_TRUE(fill.dst.pool == &env.pools[L"poolfoo"]);
	EXPECT_TRUE(fill.dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(fill.dst.pool_variable == nullptr);
	EXPECT_TRUE(fill.expression != nullptr);

	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[$a:$b]", L"$poolbar[$c:$d]"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 2u);

	const PoolVariableSpec &copy = factory.pool_variable_operations[1];
	EXPECT_TRUE(copy.expression == nullptr);
	EXPECT_TRUE(copy.src.pool == &env.pools[L"poolbar"]);
	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolfoo[$a:$b]", L"$poolbar[:$d]"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 2u);
	EXPECT_TRUE(env.warnings.back().message.find(L"is only allowed as") != std::wstring::npos);
}

static void TestUnknownPoolVariableInUserConfig()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = ini_namespace;
	unknown_variables.clear();

	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolfoo[$i]", L"2.5"));
	EXPECT_EQ(unknown_variables.size(), 1u);
	EXPECT_EQ(unknown_variables.at(L"$poolfoo[$i]"), 2.5f);

	env.persistent_pools.insert(L"PoolFoo");
	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[$i]", L"2.5"));
	EXPECT_EQ(unknown_variables.size(), 1u);
	EXPECT_EQ(factory.pool_variable_operations.size(), 1u);
	state.config.user_config.clear();
}

// The first load can run before the user config is known, and the root ini has no namespace either.
static void TestRootIniIsNotAnUnknownUserConfig()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	const std::wstring root_namespace;
	AddPools(env);
	env.pool_size = 4;
	state.config.user_config.clear();
	unknown_variables.clear();

	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[$i]", L"2.5", root_namespace));
	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[4]", L"2.5", root_namespace));
	EXPECT_TRUE(ParseCompoundLine(env, factory, L"$poolfoo[$i]", L"+", L"1", root_namespace));
	EXPECT_EQ(factory.pool_variable_operations.size(), 3u);
	EXPECT_TRUE(unknown_variables.empty());
	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolmissing[0]", L"2.5", root_namespace));
	EXPECT_TRUE(unknown_variables.empty());
}

static void TestSavedIndexPastTheEndIsUnknown()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	env.persistent_pools.insert(L"PoolFoo");
	env.pool_size = 4;
	state.config.user_config = ini_namespace;
	unknown_variables.clear();

	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[3]", L"2.5"));
	EXPECT_TRUE(unknown_variables.empty());

	EXPECT_TRUE(!ParseVariableLine(env, factory, L"$poolfoo[4]", L"2.5"));
	EXPECT_EQ(unknown_variables.size(), 1u);
	EXPECT_EQ(unknown_variables.at(L"$poolfoo[4]"), 2.5f);

	// Only the values a config saved are dropped: a mod may rely on the wrap.
	state.config.user_config.clear();
	EXPECT_TRUE(ParseVariableLine(env, factory, L"$poolfoo[4]", L"2.5"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 2u);
}

static void TestCompoundPoolVariable()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	env.static_pools.insert(L"poolfoo");
	state.config.user_config = L"user";

	EXPECT_TRUE(ParseCompoundLine(env, factory, L"$poolfoo[0]", L"+", L"1"));
	EXPECT_EQ(factory.pool_variable_operations.size(), 1u);

	const PoolVariableSpec &spec = factory.pool_variable_operations[0];
	EXPECT_EQ(EvaluateParsed(*spec.expression), 6.0f);
	EXPECT_TRUE(spec.compound_operator == nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

// The command reads the target itself: in the expression it would evaluate the index a second time.
static void TestCompoundPoolVariableWithDynamicIndex()
{
	struct Case { const wchar_t *op; float result; };
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = L"user";

	for (const Case &line : { Case{L"+", 9.0f}, Case{L"-", 1.0f}, Case{L"*", 20.0f}, Case{L"/", 1.25f}, Case{L"//", 1.0f},
			Case{L"%", 1.0f}, Case{L"**", 625.0f}, Case{L"<<", 80.0f}, Case{L">>", 0.0f}, Case{L"&", 4.0f}, Case{L"|", 5.0f},
			Case{L"^", 1.0f}, Case{L"&&", 1.0f}, Case{L"||", 1.0f} }) {
		factory.pool_variable_operations.clear();
		EXPECT_TRUE(ParseCompoundLine(env, factory, L"$poolfoo[$i]", line.op, L"$x + 2"));
		EXPECT_EQ(factory.pool_variable_operations.size(), 1u);

		const PoolVariableSpec &spec = factory.pool_variable_operations[0];
		EXPECT_TRUE(spec.dst.pool_dynamic_index != nullptr);
		EXPECT_EQ(EvaluateParsed(*spec.expression), 4.0f);
		EXPECT_EQ(spec.compound_operator->combine(5.0f, 4.0f), line.result);
	}

	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(!ParseCompoundLine(env, factory, L"$poolfoo[$i]", L"+", L"bad"));
	EXPECT_EQ(env.warnings.size(), 1u);
}

static void TestCompoundPoolVariableRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);
	state.config.user_config = L"user";

	EXPECT_TRUE(!ParseCompoundLine(env, factory, L"$poolmissing[0]", L"+", L"1"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
			== L"Unknown compound assignment target: \"$poolmissing[0] += 1\"\n - [CommandListTest] @ [mod]\n");

	EXPECT_TRUE(!ParseCompoundLine(env, factory, L"$poolfoo[*]", L"+", L"1"));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[1].message.find(L"Compound assignment target must be a single pool variable") == 0);

	EXPECT_TRUE(factory.pool_variable_operations.empty());
}

static void TestPoolBinding()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);

	ParsedResourceTarget dst;
	EXPECT_TRUE(ParseTarget(env, L"ps-t5", &dst));

	EXPECT_TRUE(ParsePoolVariableBinding(dst, L"$poolmissing", &ini_namespace, env, factory) == nullptr);
	EXPECT_TRUE(ParsePoolVariableBinding(dst, L"$poolfoo[0]", &ini_namespace, env, factory) == nullptr);
	EXPECT_TRUE(ParsePoolVariableBinding(dst, L"resourcefoo", &ini_namespace, env, factory) == nullptr);
	EXPECT_TRUE(factory.pool_bindings.empty());
	EXPECT_TRUE(dst.spec.type == ResourceCopyTargetType::SHADER_RESOURCE);
	EXPECT_EQ(dst.spec.slot, 5u);

	EXPECT_TRUE(ParsePoolVariableBinding(dst, L"$poolfoo", &ini_namespace, env, factory) != nullptr);
	EXPECT_EQ(factory.pool_bindings.size(), 1u);
	EXPECT_TRUE(factory.pool_bindings[0].pool == &env.pools[L"poolfoo"]);
	EXPECT_EQ(factory.pool_bindings[0].dst.spec.slot, 5u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPoolBindingOnlyForShaderResources()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddPools(env);

	ParsedResourceTarget unordered;
	EXPECT_TRUE(ParseTarget(env, L"ps-u1", &unordered));
	EXPECT_TRUE(ParsePoolVariableBinding(unordered, L"$poolfoo", &ini_namespace, env, factory) == nullptr);

	ParsedResourceTarget indexed;
	EXPECT_TRUE(ParseTarget(env, L"ps-t[$i]", &indexed));
	EXPECT_TRUE(ParsePoolVariableBinding(indexed, L"$poolfoo", &ini_namespace, env, factory) == nullptr);
	EXPECT_TRUE(factory.pool_bindings.empty());
}

int main()
{
	TestPoolReferenceAndNull();
	TestPoolReferenceLinksFlags();
	TestDeepPoolCopyWarns();
	TestPoolCopyRejected();
	TestPoolVariableOperation();
	TestPoolVariableNull();
	TestPoolVariableRange();
	TestUnknownPoolVariableInUserConfig();
	TestRootIniIsNotAnUnknownUserConfig();
	TestSavedIndexPastTheEndIsUnknown();
	TestCompoundPoolVariable();
	TestCompoundPoolVariableWithDynamicIndex();
	TestCompoundPoolVariableRejected();
	TestPoolBinding();
	TestPoolBindingOnlyForShaderResources();
	return 0;
}
