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

struct Fixture {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	ScriptProgram pre, post;

	Fixture()
	{
		command_list_globals.insert({L"$result", ScriptVariable(L"$result", 0.0f, VariableFlags::NONE)});
		env.pools[L"poolfoo"].name = L"PoolFoo";
		env.resources[L"resourcebuf"].name = L"ResourceBuf";
	}

	bool StoreAsync(const std::wstring &value)
	{
		return ParseStoreAsyncCommand(section, L"store_async", value, &ini_namespace, {nullptr, nullptr, &pre, &post}, env, factory);
	}

	bool Store(const std::wstring &value)
	{
		return ParseStoreCommand(section, L"store", value, &ini_namespace, {nullptr, nullptr, &pre, &post}, env, factory);
	}
};

}

static void TestVariableTarget()
{
	Fixture test;

	EXPECT_TRUE(test.StoreAsync(L"$result, resourcebuf, $offset + 4"));
	EXPECT_EQ(test.factory.async_stores.size(), 1u);
	EXPECT_TRUE(test.factory.stores.empty());

	const StoreSpec &spec = test.factory.async_stores[0];
	EXPECT_TRUE(spec.section == section);
	EXPECT_TRUE(spec.variable == &command_list_globals.find(L"$result")->second);
	EXPECT_TRUE(!spec.pool_variable);
	EXPECT_TRUE(spec.source.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_EQ(EvaluateParsed(*spec.offset), 14.0f);
	EXPECT_EQ(test.pre.commands.size(), 1u);
	EXPECT_TRUE(test.pre.commands[0]->ini_line == L"[CommandListTest] store_async = $result, resourcebuf, $offset + 4");
}

static void TestPoolIndexTarget()
{
	Fixture test;

	EXPECT_TRUE(test.StoreAsync(L"$poolfoo[2], resourcebuf, 0"));
	EXPECT_TRUE(test.StoreAsync(L"$poolfoo[$offset], resourcebuf, 0"));
	EXPECT_EQ(test.factory.async_stores.size(), 2u);

	for (const StoreSpec &spec : test.factory.async_stores) {
		EXPECT_TRUE(!spec.variable);
		EXPECT_TRUE(spec.pool_variable->pool == &test.env.pools[L"poolfoo"]);
		EXPECT_TRUE(spec.pool_variable->spec.type == ResourceCopyTargetType::VARIABLE);
	}

	EXPECT_EQ(EvaluateParsed(*test.factory.async_stores[1].pool_variable->pool_dynamic_index), 10.0f);
}

static void TestPoolRangeTarget()
{
	Fixture test;

	EXPECT_TRUE(test.StoreAsync(L"$poolfoo[0:15], resourcebuf, 0"));
	EXPECT_TRUE(test.StoreAsync(L"$poolfoo[$offset:$offset + 3], resourcebuf, 8"));
	EXPECT_EQ(test.factory.async_stores.size(), 2u);

	const ParsedResourceTarget &literal = *test.factory.async_stores[0].pool_variable;
	EXPECT_TRUE(literal.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_EQ(EvaluateParsed(*literal.range_start), 0.0f);
	EXPECT_EQ(EvaluateParsed(*literal.range_end), 15.0f);

	const ParsedResourceTarget &computed = *test.factory.async_stores[1].pool_variable;
	EXPECT_EQ(EvaluateParsed(*computed.range_start), 10.0f);
	EXPECT_EQ(EvaluateParsed(*computed.range_end), 13.0f);
}

static void TestRejectedTargets()
{
	Fixture test;
	size_t warnings = 0;

	for (const wchar_t *target : {L"$missing", L"$poolfoo[*]", L"$poolfoo[]", L"$poolfoo[0:]", L"$poolfoo[:3]",
			L"$poolmissing[0:3]", L"poolfoo[0:3]", L"resourcebuf", L"ps-t0"}) {
		EXPECT_FALSE(test.StoreAsync(std::wstring(target) + L", resourcebuf, 0"));
		EXPECT_TRUE(test.env.warnings.size() > warnings);
		warnings = test.env.warnings.size();
	}

	EXPECT_TRUE(test.factory.async_stores.empty());
	EXPECT_TRUE(test.pre.commands.empty());
}

static void TestRejectedArguments()
{
	Fixture test;
	size_t warnings = 0;

	for (const wchar_t *value : {L"", L"$result", L"$result resourcebuf, 0", L"$result, nothing, 0", L"$result, resourcebuf",
			L"$result, resourcebuf, 0, 1", L"$result, resourcebuf, bad", L"$poolfoo[0:3], poolfoo[0:3], 0"}) {
		EXPECT_FALSE(test.StoreAsync(value));
		EXPECT_TRUE(test.env.warnings.size() > warnings);
		warnings = test.env.warnings.size();
	}

	EXPECT_TRUE(test.factory.async_stores.empty());
}

static void TestStoreStillRejectsRanges()
{
	Fixture test;

	EXPECT_FALSE(test.Store(L"$poolfoo[0:3], resourcebuf, 0"));
	EXPECT_EQ(test.env.warnings.size(), 1u);
	EXPECT_TRUE(test.factory.stores.empty());
}

int main()
{
	TestVariableTarget();
	TestPoolIndexTarget();
	TestPoolRangeTarget();
	TestRejectedTargets();
	TestRejectedArguments();
	TestStoreStillRejectsRanges();

	return 0;
}
