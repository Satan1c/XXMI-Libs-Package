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

struct Lists {
	ScriptProgram explicit_list, pre, post;

	CommandListTargets Targets(const bool explicit_chosen = false)
	{
		return {explicit_chosen ? &explicit_list : nullptr, nullptr, &pre, &post};
	}
};

bool Store(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &value)
{
	return ParseStoreCommand(section, L"store", value, &ini_namespace, lists.Targets(), env, factory);
}

void AddVariable(const wchar_t *name, const VariableFlags flags = VariableFlags::NONE)
{
	command_list_globals.insert({name, ScriptVariable(name, 0.0f, flags)});
}

}

static void TestVariableDestination()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(Store(env, factory, lists, L"$result, resourcebuf, $offset + 4"));
	EXPECT_EQ(factory.stores.size(), 1u);

	const StoreSpec &spec = factory.stores[0];
	EXPECT_TRUE(spec.section == section);
	EXPECT_TRUE(spec.variable == &command_list_globals.find(L"$result")->second);
	EXPECT_TRUE(!spec.pool_variable);
	EXPECT_TRUE(spec.source.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_EQ(EvaluateParsed(*spec.offset), 14.0f);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] store = $result, resourcebuf, $offset + 4");
}

static void TestPoolVariableDestination()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(Store(env, factory, lists, L"$poolfoo[0], resourcebuf, 0"));
	EXPECT_EQ(factory.stores.size(), 1u);
	EXPECT_TRUE(!factory.stores[0].variable);
	EXPECT_TRUE(factory.stores[0].pool_variable.has_value());
	EXPECT_TRUE(factory.stores[0].pool_variable->pool == &env.pools[L"poolfoo"]);
}

static void TestSourceIsNotedForCaching()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(Store(env, factory, lists, L"$result, resourcebuf, 0"));
	EXPECT_EQ(env.cache_read_notes.size(), 1u);
	EXPECT_TRUE(env.cache_read_notes[0].type == ResourceCopyTargetType::CUSTOM_RESOURCE);
}

static void TestPoolRangeDestination()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(Store(env, factory, lists, L"$poolfoo[0:15], resourcebuf, 5"));
	EXPECT_TRUE(Store(env, factory, lists, L"$poolfoo[$offset:$offset], resourcebuf, 5"));
	EXPECT_EQ(factory.stores.size(), 2u);
	EXPECT_TRUE(factory.async_stores.empty());

	const ParsedResourceTarget &literal = *factory.stores[0].pool_variable;
	EXPECT_TRUE(literal.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(literal.pool == &env.pools[L"poolfoo"]);
	EXPECT_EQ(EvaluateParsed(*literal.range_start), 0.0f);
	EXPECT_EQ(EvaluateParsed(*literal.range_end), 15.0f);

	const ParsedResourceTarget &one_element = *factory.stores[1].pool_variable;
	EXPECT_TRUE(one_element.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_EQ(EvaluateParsed(*one_element.range_start), 10.0f);
	EXPECT_EQ(EvaluateParsed(*one_element.range_end), 10.0f);
}

// Store took this before it took ranges, unlike store_async:
static void TestWholePoolDestination()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(Store(env, factory, lists, L"$poolfoo[], resourcebuf, 0"));
	EXPECT_EQ(factory.stores.size(), 1u);

	const ParsedResourceTarget &whole_pool = *factory.stores[0].pool_variable;
	EXPECT_TRUE(whole_pool.spec.type == ResourceCopyTargetType::POOL);
	EXPECT_TRUE(whole_pool.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
}

static void TestRejectedRanges()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.resources[L"resourcebuf"].name = L"ResourceBuf";
	size_t warnings = 0;

	for (const wchar_t *value : {L"$poolfoo[*], resourcebuf, 0", L"$poolfoo[0:], resourcebuf, 0", L"$poolfoo[:3], resourcebuf, 0",
			L"$poolfoo[:], resourcebuf, 0", L"$poolmissing[0:3], resourcebuf, 0", L"poolfoo[0:3], resourcebuf, 0",
			L"ps-t[0:3], resourcebuf, 0", L"$poolfoo[0:3], poolfoo[0:3], 0", L"$poolfoo[0:3], resourcebuf"}) {
		EXPECT_FALSE(Store(env, factory, lists, value));
		EXPECT_TRUE(env.warnings.size() > warnings);
		warnings = env.warnings.size();
	}

	EXPECT_TRUE(factory.stores.empty());
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestRejectedLines()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(!Store(env, factory, lists, L"$missing, resourcebuf, 0"));
	EXPECT_TRUE(!Store(env, factory, lists, L"$result resourcebuf, 0"));
	EXPECT_TRUE(!Store(env, factory, lists, L"$result, nothing, 0"));
	EXPECT_TRUE(!Store(env, factory, lists, L"$result, resourcebuf"));
	EXPECT_TRUE(!Store(env, factory, lists, L"$result, resourcebuf, 0, 1"));
	EXPECT_TRUE(factory.stores.empty());
	EXPECT_EQ(env.warnings.size(), 5u);
}

static void TestBadOffsetReportsTheSyntaxError()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(!Store(env, factory, lists, L"$result, resourcebuf, bad"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
}

static void TestUnterminatedTargetBracketIsRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");

	EXPECT_FALSE(Store(env, factory, lists, L"$result, ResourceFoo[(]), 0"));
	EXPECT_FALSE(Store(env, factory, lists, L"$result, ResourceFoo[\"(\"], 0"));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(factory.stores.empty());
}

static void TestListChoice()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddVariable(L"$result");
	env.resources[L"resourcebuf"].name = L"ResourceBuf";

	EXPECT_TRUE(ParseStoreCommand(section, L"store", L"$result, resourcebuf, 0", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
}

int main()
{
	TestVariableDestination();
	TestPoolVariableDestination();
	TestSourceIsNotedForCaching();
	TestPoolRangeDestination();
	TestWholePoolDestination();
	TestRejectedRanges();
	TestRejectedLines();
	TestBadOffsetReportsTheSyntaxError();
	TestUnterminatedTargetBracketIsRejected();
	TestListChoice();
	return 0;
}
