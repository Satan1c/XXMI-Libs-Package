#include "Core/State/CoreState.h"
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

bool Draw(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const wchar_t *key,
		const std::wstring &value)
{
	return ParseDrawCommand(section, key, value, &ini_namespace, lists.Targets(), env, factory);
}

float Value(const DrawSpec &spec, const size_t index)
{
	return EvaluateParsed(*spec.args[index]);
}

}

static void TestArgumentsAreSplitAtCommas()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Draw(env, factory, lists, L"draw", L"3, $v"));
	EXPECT_EQ(factory.draws.size(), 1u);
	EXPECT_TRUE(factory.draws[0].type == DrawCommandType::DRAW);
	EXPECT_TRUE(factory.draws[0].section == section);
	EXPECT_EQ(Value(factory.draws[0], 0), 3.0f);
	EXPECT_EQ(Value(factory.draws[0], 1), 4.0f);
	EXPECT_TRUE(!factory.draws[0].args[2]);
	EXPECT_TRUE(!factory.draws[0].indirect_buffer);
}

static void TestArgumentCountMustMatch()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Draw(env, factory, lists, L"draw", L"3"));
	EXPECT_TRUE(!Draw(env, factory, lists, L"draw", L"3, 0, 1"));
	EXPECT_TRUE(Draw(env, factory, lists, L"drawindexedinstanced", L"1, 2, 3, 4, 5"));
	EXPECT_TRUE(!Draw(env, factory, lists, L"drawindexedinstanced", L"1, 2, 3, 4"));
	EXPECT_EQ(factory.draws.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.size() == 1u);
}

static void TestEveryKeyHasItsType()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Draw(env, factory, lists, L"drawindexed", L"1, 2, 3"));
	EXPECT_TRUE(Draw(env, factory, lists, L"drawinstanced", L"1, 2, 3, 4"));
	EXPECT_TRUE(Draw(env, factory, lists, L"dispatch", L"1, 2, 3"));
	EXPECT_TRUE(factory.draws[0].type == DrawCommandType::DRAW_INDEXED);
	EXPECT_TRUE(factory.draws[1].type == DrawCommandType::DRAW_INSTANCED);
	EXPECT_TRUE(factory.draws[2].type == DrawCommandType::DISPATCH);
}

static void TestKeywordsTakeNoArguments()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Draw(env, factory, lists, L"draw", L"from_caller"));
	EXPECT_TRUE(Draw(env, factory, lists, L"draw", L"auto"));
	EXPECT_TRUE(Draw(env, factory, lists, L"drawindexed", L"auto"));
	EXPECT_TRUE(Draw(env, factory, lists, L"drawindexedinstanced", L"auto"));
	EXPECT_TRUE(Draw(env, factory, lists, L"drawauto", L"whatever"));
	EXPECT_TRUE(factory.draws[0].type == DrawCommandType::FROM_CALLER);
	EXPECT_TRUE(factory.draws[1].type == DrawCommandType::AUTO_VERTEX_COUNT);
	EXPECT_TRUE(factory.draws[2].type == DrawCommandType::AUTO_INDEX_COUNT);
	EXPECT_TRUE(factory.draws[3].type == DrawCommandType::AUTO_INDEX_INSTANCE_COUNT);
	EXPECT_TRUE(factory.draws[4].type == DrawCommandType::DRAW_AUTO);
	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(!Draw(env, factory, lists, L"drawinstanced", L"auto"));
}

static void TestUnknownKeyAndBadExpression()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Draw(env, factory, lists, L"unknown", L"1, 2"));
	EXPECT_TRUE(env.warnings.empty());

	EXPECT_TRUE(!Draw(env, factory, lists, L"draw", L"1, bad"));
	EXPECT_TRUE(factory.draws.empty() && lists.pre.commands.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
}

static void TestIndirectBufferComesFirst()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Draw(env, factory, lists, L"drawinstancedindirect", L"resourcefoo, 16"));
	EXPECT_EQ(factory.draws.size(), 1u);
	EXPECT_TRUE(factory.draws[0].type == DrawCommandType::DRAW_INSTANCED_INDIRECT);
	EXPECT_TRUE(factory.draws[0].indirect_buffer.has_value());
	EXPECT_TRUE(factory.draws[0].indirect_buffer->spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_EQ(Value(factory.draws[0], 0), 16.0f);

	const FakeResource &resource = env.resources[L"resourcefoo"];
	EXPECT_EQ(resource.requested.size(), 1u);
	EXPECT_TRUE(resource.requested[0].misc == ResourceMiscFlags::DRAWINDIRECT_ARGS);
	EXPECT_TRUE(resource.requested[0].bind == CustomResourceBindFlags::INVALID);
}

static void TestIndirectBufferNeedsAnArgumentAfterIt()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(!Draw(env, factory, lists, L"dispatchindirect", L"resourcefoo"));
	EXPECT_TRUE(!Draw(env, factory, lists, L"dispatchindirect", L"resourcefoo, 0, 1"));
	EXPECT_TRUE(!Draw(env, factory, lists, L"dispatchindirect", L"ps-t0, 0, 1"));
	EXPECT_TRUE(factory.draws.empty());
}

static void TestIncompatibleIndirectBufferWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";
	env.resources[L"resourcefoo"].flags.bind = CustomResourceBindFlags::CONSTANT_BUFFER;

	EXPECT_TRUE(!Draw(env, factory, lists, L"dispatchindirect", L"resourcefoo, 0"));
	EXPECT_TRUE(factory.draws.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
			== L"To use resources with incompatible flags explicitly add 'copy' keyword, e.g. 'vs-cb0 = copy ResourceRWBufferCB'\n"
			   L" - [CommandListTest] @ [mod]\n");
}

static void TestListChoice()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(ParseDrawCommand(section, L"draw", L"1, 2", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.post.commands.empty());
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] draw = 1, 2");

	EXPECT_TRUE(ParseDrawCommand(section, L"draw", L"1, 2", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_EQ(env.finalised_commands.size(), 2u);
}

int main()
{
	TestArgumentsAreSplitAtCommas();
	TestArgumentCountMustMatch();
	TestEveryKeyHasItsType();
	TestKeywordsTakeNoArguments();
	TestUnknownKeyAndBadExpression();
	TestIndirectBufferComesFirst();
	TestIndirectBufferNeedsAnArgumentAfterIt();
	TestIncompatibleIndirectBufferWarns();
	TestListChoice();
	return 0;
}
