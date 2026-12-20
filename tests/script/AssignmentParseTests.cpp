// Variable and IniParams assignment lines, parsed into the portable commands.
#include "Core/Commands/ScriptCommands.h"
#include "Core/State/CoreState.h"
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
	ScriptProgram pre;
	VariableScope scope;

	Lists()
	{
		scope.emplace_front();
		pre.scope = &scope;
	}
};

void DeclareGlobal(const wchar_t *name, const VariableFlags flags = VariableFlags::NONE)
{
	command_list_globals.insert({name, ScriptVariable(name, 3.0f, flags)});
}

bool ParseVariable(RecordingParseEnvironment &env, Lists &lists, const wchar_t *key, const wchar_t *value,
		const std::wstring *raw = nullptr, const std::wstring &name_space = ini_namespace)
{
	const std::wstring val = value;

	return ParseVariableAssignment(section, key, &val, raw, &lists.pre, &lists.pre, &name_space, env);
}

}

static void TestFormatLogFloatKeepsTinyValuesVisible()
{
	EXPECT_TRUE(FormatLogFloat(0.5f) == L"0.500000");
	EXPECT_TRUE(FormatLogFloat(0.0f) == L"0.000000");
	EXPECT_TRUE(FormatLogFloat(0.0005f) == L"0.000500000024");
	EXPECT_TRUE(FormatLogFloat(-0.0005f) == L"-0.000500000024");
}

static void TestVariableAssignmentBuildsTheCommand()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$known");

	EXPECT_TRUE(ParseVariable(env, lists, L"$known", L"$x + 1"));
	EXPECT_EQ(lists.pre.commands.size(), 1u);

	const auto &command = dynamic_cast<VariableAssignment &>(*lists.pre.commands[0]);
	EXPECT_TRUE(command.var == &command_list_globals.at(L"$known"));
	EXPECT_EQ(EvaluateParsed(*command.expression), 3.0f);
	EXPECT_TRUE(command.ini_line == L"[CommandListTest] $known = $x + 1");
	EXPECT_TRUE(command.format_value(1.0f) == FormatLogFloat(1.0f));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestLinesThatAreNotVariablesAreLeftAlone()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(!ParseVariable(env, lists, L"x", L"1"));
	EXPECT_TRUE(!ParseVariable(env, lists, L"$PoolFoo[0]", L"1"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnparsableValueAddsNothing()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$known");

	EXPECT_TRUE(!ParseVariable(env, lists, L"$known", L"$nothing"));
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestLockedVariableFailsWithItsError()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$fixed", VariableFlags::LOCKED);

	EXPECT_TRUE(!ParseVariable(env, lists, L"$fixed", L"1"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(!env.warnings.empty());
}

static void TestLocalDeclarationOnly()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring raw = L"local $tmp";

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &raw));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_EQ(lists.pre.static_vars.front().name == L"$tmp", true);
	EXPECT_TRUE(lists.scope.front().contains(L"$tmp"));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestLocalDeclarationWithValue()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(ParseVariable(env, lists, L"local $tmp", L"$x"));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(dynamic_cast<VariableAssignment &>(*lists.pre.commands[0]).var == lists.scope.front().at(L"$tmp"));
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] local $tmp = $x");
}

static void TestIllegalLocalNamesWarn()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring bad = L"local $Bad";
	const std::wstring twice = L"local $tmp";

	EXPECT_TRUE(!ParseVariable(env, lists, L"", L"", &bad));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Illegal local variable name:  \"$Bad\"\n - [CommandListTest]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &twice));
	EXPECT_TRUE(!ParseVariable(env, lists, L"", L"", &twice));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[1].message == L"Illegal redeclaration of local variable \"$tmp\"\n - [CommandListTest]\n");
}

static void TestLocalMaskingAGlobalIsOnlyANotice()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$masked");
	const std::wstring raw = L"local $masked";

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &raw));
	EXPECT_TRUE(env.warnings.empty());
	EXPECT_EQ(env.notices.size(), 1u);
	EXPECT_TRUE(env.notices[0] == L"Local \"$masked\" masks a global variable with the same name\n - [CommandListTest]\n");
}

static void TestUserConfigRemembersWhatIsNoLongerPersistent()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring saved_user_config = core_state().config.user_config;
	DeclareGlobal(L"$notpersistent");
	core_state().config.user_config = L"user";

	EXPECT_TRUE(!ParseVariable(env, lists, L"$notpersistent", L"2.5", nullptr, L"user"));
	EXPECT_TRUE(!ParseVariable(env, lists, L"$gone", L"1.5", nullptr, L"user"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_EQ(unknown_variables.at(L"$notpersistent"), 2.5f);
	EXPECT_EQ(unknown_variables.at(L"$gone"), 1.5f);

	core_state().config.user_config = saved_user_config;
}

static void TestIniParamOverrideReservesItsSlot()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring val = L"$x * 2";
	const int reserved_before = core_state().config.iniParamsReserved;

	EXPECT_TRUE(ParseIniParamOverride(section, L"y3", &val, &lists.pre, &ini_namespace, env));
	EXPECT_EQ(lists.pre.commands.size(), 1u);

	const auto &command = dynamic_cast<ParamOverride &>(*lists.pre.commands[0]);
	EXPECT_EQ(EvaluateParsed(*command.expression), 4.0f);
	EXPECT_TRUE(command.ini_line == L"[CommandListTest] y3 = $x * 2");
	EXPECT_TRUE(core_state().config.iniParamsReserved > reserved_before);
}

static void TestIniParamOverrideRejectsOtherKeys()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring val = L"1";

	EXPECT_TRUE(!ParseIniParamOverride(section, L"notaparam", &val, &lists.pre, &ini_namespace, env));
	EXPECT_TRUE(lists.pre.commands.empty());
}

int main()
{
	TestFormatLogFloatKeepsTinyValuesVisible();
	TestVariableAssignmentBuildsTheCommand();
	TestLinesThatAreNotVariablesAreLeftAlone();
	TestUnparsableValueAddsNothing();
	TestLockedVariableFailsWithItsError();
	TestLocalDeclarationOnly();
	TestLocalDeclarationWithValue();
	TestIllegalLocalNamesWarn();
	TestLocalMaskingAGlobalIsOnlyANotice();
	TestUserConfigRemembersWhatIsNoLongerPersistent();
	TestIniParamOverrideReservesItsSlot();
	TestIniParamOverrideRejectsOtherKeys();
	return 0;
}
