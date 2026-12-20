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

bool Clear(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &value)
{
	return ParseClearViewCommand(section, L"clear", value, &ini_namespace, lists.Targets(), env, factory);
}

}

static void TestColourValuesAreFloatsAndIntegers()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Clear(env, factory, lists, L"resourcefoo 1.5 2 0.25"));
	EXPECT_EQ(factory.clears.size(), 1u);

	const ClearViewSpec &spec = factory.clears[0];
	EXPECT_TRUE(spec.target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_EQ(spec.float_values[0], 1.5f);
	EXPECT_EQ(spec.float_values[1], 2.0f);
	EXPECT_EQ(spec.float_values[2], 0.25f);
	EXPECT_EQ(spec.uint_values[0], 1u);
	EXPECT_EQ(spec.uint_values[1], 2u);
	EXPECT_EQ(spec.uint_values[2], 0u);
	EXPECT_TRUE(!spec.clear_uav_uint);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] clear = resourcefoo 1.5 2 0.25");
}

static void TestLastValueFillsTheOtherChannels()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Clear(env, factory, lists, L"resourcefoo 3"));
	EXPECT_TRUE(Clear(env, factory, lists, L"resourcefoo"));
	for (size_t i = 0; i < 4; i++) {
		EXPECT_EQ(factory.clears[0].float_values[i], 3.0f);
		EXPECT_EQ(factory.clears[0].uint_values[i], 3u);
		EXPECT_EQ(factory.clears[1].float_values[i], 0.0f);
	}
}

static void TestHexValueKeepsAllBits()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Clear(env, factory, lists, L"resourcefoo 0xffffffff 0x3f800000"));
	EXPECT_TRUE(factory.clears[0].clear_uav_uint);
	EXPECT_EQ(factory.clears[0].uint_values[0], 0xffffffffu);
	EXPECT_EQ(factory.clears[0].uint_values[1], 0x3f800000u);
	EXPECT_EQ(factory.clears[0].float_values[1], 1.0f);
}

static void TestDepthAndStencilValues()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Clear(env, factory, lists, L"resourcefoo depth stencil 0.5 7"));
	EXPECT_TRUE(factory.clears[0].clear_depth && factory.clears[0].clear_stencil);
	EXPECT_EQ(factory.clears[0].depth_value, 0.5f);
	EXPECT_EQ(factory.clears[0].stencil_value, 7);

	// Only the stencil: the first value is its value.
	EXPECT_TRUE(Clear(env, factory, lists, L"stencil 9 resourcefoo"));
	EXPECT_TRUE(!factory.clears[1].clear_depth && factory.clears[1].clear_stencil);
	EXPECT_EQ(factory.clears[1].stencil_value, 9);
}

static void TestIntOptionAndWordOrder()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(Clear(env, factory, lists, L"int 1 resourcefoo"));
	EXPECT_TRUE(factory.clears[0].clear_uav_uint);
	EXPECT_EQ(factory.clears[0].uint_values[3], 1u);
	EXPECT_TRUE(factory.clears[0].target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
}

static void TestRejectedLines()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(!Clear(env, factory, lists, L"1 2 3"));
	EXPECT_TRUE(!Clear(env, factory, lists, L"resourcefoo bogus"));
	EXPECT_TRUE(!Clear(env, factory, lists, L"resourcefoo 1 2 3 4 5"));
	EXPECT_TRUE(!Clear(env, factory, lists, L"resourcefoo  1"));
	EXPECT_TRUE(!Clear(env, factory, lists, L"resourcefoo 1x"));
	EXPECT_TRUE(factory.clears.empty() && lists.pre.commands.empty());
}

static void TestListChoice()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"].name = L"ResourceFoo";

	EXPECT_TRUE(ParseClearViewCommand(section, L"clear", L"resourcefoo", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
}

int main()
{
	TestColourValuesAreFloatsAndIntegers();
	TestLastValueFillsTheOtherChannels();
	TestHexValueKeepsAllBits();
	TestDepthAndStencilValues();
	TestIntOptionAndWordOrder();
	TestRejectedLines();
	TestListChoice();
	return 0;
}
