#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState state;

CoreState &core_state()
{
	return state;
}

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

bool Run(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &value)
{
	return ParseRunShaderCommand(section, L"run", value, &ini_namespace, lists.Targets(), env, factory);
}

}

static void TestShaderIsLookedUpByName()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.shaders[L"customshaderfoo"].name = L"CustomShaderFoo";

	EXPECT_TRUE(Run(env, factory, lists, L"customshaderfoo"));
	EXPECT_EQ(factory.shader_runs.size(), 1u);
	EXPECT_TRUE(factory.shader_runs[0].shader == &env.shaders[L"customshaderfoo"]);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] run = customshaderfoo");
}

static void TestNamespacedShaderWins()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.shaders[L"customshaderfoo"].name = L"Global";
	env.shaders[L"customshader\\mod\\foo"].name = L"Namespaced";

	EXPECT_TRUE(Run(env, factory, lists, L"customshaderfoo"));
	EXPECT_TRUE(factory.shader_runs[0].shader == &env.shaders[L"customshader\\mod\\foo"]);
}

static void TestUnknownShaderIsRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.shaders[L"customshaderfoo"].name = L"CustomShaderFoo";

	EXPECT_TRUE(!Run(env, factory, lists, L"customshaderbar"));
	EXPECT_TRUE(!Run(env, factory, lists, L"nothing"));
	EXPECT_TRUE(factory.shader_runs.empty() && lists.pre.commands.empty());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestListChoice()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.shaders[L"customshaderfoo"].name = L"CustomShaderFoo";

	EXPECT_TRUE(ParseRunShaderCommand(section, L"run", L"customshaderfoo", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
}

int main()
{
	TestShaderIsLookedUpByName();
	TestNamespacedShaderWins();
	TestUnknownShaderIsRejected();
	TestListChoice();
	return 0;
}
