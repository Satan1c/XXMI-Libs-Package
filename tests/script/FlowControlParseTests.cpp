#include "Core/Commands/ScriptCommands.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

struct Lists {
	ScriptProgram pre, post;
	VariableScope scope;

	Lists()
	{
		scope.emplace_front();
		pre.scope = &scope;
		post.scope = &scope;
	}

	CommandListTargets Targets() { return {nullptr, nullptr, &pre, &post}; }
};

bool Parse(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &line)
{
	return ParseFlowControlCommand(section, line, &ini_namespace, lists.Targets(), env, factory);
}

size_t ScopeDepth(const Lists &lists)
{
	return std::distance(lists.scope.begin(), lists.scope.end());
}

}

static void TestIfRegistersBranchesAndOpensAScope()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"if $x > 1"));
	EXPECT_EQ(env.registered_branches.size(), 1u);
	EXPECT_EQ(EvaluateParsed(*dynamic_cast<xxmi::IfCommand &>(*lists.pre.commands[0]).expression), 1.0f);
	EXPECT_EQ(ScopeDepth(lists), 2u);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_EQ(lists.post.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] if $x > 1");
}

static void TestUnparsableConditionStillRegistersTheBranches()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"if ???"));
	EXPECT_EQ(env.registered_branches.size(), 1u);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
	EXPECT_EQ(ScopeDepth(lists), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestElseIfAddsAPlaceholderBeforeTheNestedIf()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"if 1"));
	EXPECT_TRUE(Parse(env, factory, lists, L"elif 2"));
	EXPECT_TRUE(Parse(env, factory, lists, L"else if 3"));
	EXPECT_EQ(factory.else_placeholders, 2);
	EXPECT_EQ(env.registered_branches.size(), 3u);
	EXPECT_EQ(ScopeDepth(lists), 2u);
}

static void TestElseAddsAPlaceholderAndClearsTheScopeLevel()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	VariableScope &scope = lists.scope;
	ScriptVariable local(L"$\\local", 0, VariableFlags::NONE);

	EXPECT_TRUE(Parse(env, factory, lists, L"if 1"));
	scope.front().insert({L"$\\local", &local});

	EXPECT_TRUE(Parse(env, factory, lists, L"else"));
	EXPECT_EQ(factory.else_placeholders, 1);
	EXPECT_TRUE(scope.front().empty());
	EXPECT_TRUE(lists.pre.commands.back()->ini_line == L"[CommandListTest] else");
}

static void TestEndIfClosesTheBranchesAndPopsTheScope()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"if 1"));
	EXPECT_TRUE(Parse(env, factory, lists, L"else"));
	EXPECT_TRUE(Parse(env, factory, lists, L"endif"));
	EXPECT_EQ(ScopeDepth(lists), 1u);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_EQ(lists.post.commands.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestEndIfWithoutIfWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"endif"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Statement \"endif\" missing \"if\"\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
	EXPECT_EQ(ScopeDepth(lists), 1u);
}

static void TestOtherLinesAreNotFlowControl()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"iffy = 1"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"else "));
	EXPECT_TRUE(!Parse(env, factory, lists, L"endif now"));
	EXPECT_TRUE(env.registered_branches.empty());
	EXPECT_TRUE(env.warnings.empty());
	EXPECT_TRUE(lists.pre.commands.empty());
}

int main()
{
	TestIfRegistersBranchesAndOpensAScope();
	TestUnparsableConditionStillRegistersTheBranches();
	TestElseIfAddsAPlaceholderBeforeTheNestedIf();
	TestElseAddsAPlaceholderAndClearsTheScopeLevel();
	TestEndIfClosesTheBranchesAndPopsTheScope();
	TestEndIfWithoutIfWarns();
	TestOtherLinesAreNotFlowControl();

	return 0;
}
