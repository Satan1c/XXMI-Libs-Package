#include "Script/Commands/ParseEnvironment.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <memory>
#include <string>

using namespace xxmi;

namespace {

class NoopCommand : public ScriptCommand {
public:
	void run(ExecutionContext &) override {}
};

const wchar_t *const section = L"CommandListTest";

std::unique_ptr<ScriptCommand> NewCommand(ScriptCommand **raw = nullptr)
{
	auto command = std::make_unique<NoopCommand>();
	if (raw)
		*raw = command.get();

	return command;
}

}

static void TestExplicitListTakesTheCommandAlone()
{
	RecordingParseEnvironment env;
	ScriptProgram explicit_list, sensible, pre, post;
	ScriptCommand *raw;

	EXPECT_TRUE(AddCommandToList(env, NewCommand(&raw), {&explicit_list, &sensible, &pre, &post}, section, L"run", nullptr));
	EXPECT_EQ(explicit_list.commands.size(), 1u);
	EXPECT_TRUE(explicit_list.commands[0].get() == raw);
	EXPECT_TRUE(sensible.commands.empty() && pre.commands.empty() && post.commands.empty());
}

static void TestSensibleListBeatsPreAndPost()
{
	RecordingParseEnvironment env;
	ScriptProgram sensible, pre, post;

	EXPECT_TRUE(AddCommandToList(env, NewCommand(), {nullptr, &sensible, &pre, &post}, section, L"run", nullptr));
	EXPECT_EQ(sensible.commands.size(), 1u);
	EXPECT_TRUE(pre.commands.empty() && post.commands.empty());
}

static void TestPreAndPostShareOneCommand()
{
	RecordingParseEnvironment env;
	ScriptProgram pre, post;
	ScriptCommand *raw;

	EXPECT_TRUE(AddCommandToList(env, NewCommand(&raw), {nullptr, nullptr, &pre, &post}, section, L"run", nullptr));
	EXPECT_EQ(pre.commands.size(), 1u);
	EXPECT_EQ(post.commands.size(), 1u);
	EXPECT_TRUE(pre.commands[0].get() == raw && post.commands[0].get() == raw);
	EXPECT_EQ(pre.commands[0].use_count(), 2);
}

static void TestMissingPostListIsSkipped()
{
	RecordingParseEnvironment env;
	ScriptProgram pre;

	EXPECT_TRUE(AddCommandToList(env, NewCommand(), {nullptr, nullptr, &pre, nullptr}, section, L"run", nullptr));
	EXPECT_EQ(pre.commands.size(), 1u);
	EXPECT_EQ(pre.commands[0].use_count(), 1);
}

static void TestIniLineIsSetBeforeFinalise()
{
	RecordingParseEnvironment env;
	ScriptProgram pre;
	ScriptCommand *raw;
	const std::wstring value = L"vb0";

	EXPECT_TRUE(AddCommandToList(env, NewCommand(&raw), {nullptr, &pre, nullptr, nullptr}, section, L"draw", &value));
	EXPECT_TRUE(raw->ini_line == L"[CommandListTest] draw = vb0");
	EXPECT_EQ(env.finalised_commands.size(), 1u);
	EXPECT_TRUE(env.finalised_commands[0] == raw);
	EXPECT_TRUE(env.finalised_ini_lines[0] == L"[CommandListTest] draw = vb0");
}

static void TestIniLineWithoutValueOrSection()
{
	RecordingParseEnvironment env;
	ScriptProgram pre;
	ScriptCommand *with_key, *without_section;

	EXPECT_TRUE(AddCommandToList(env, NewCommand(&with_key), {nullptr, &pre, nullptr, nullptr}, section, L"skip", nullptr));
	EXPECT_TRUE(with_key->ini_line == L"[CommandListTest] skip");

	auto command = NewCommand(&without_section);
	command->ini_line = L"set by the parser";
	EXPECT_TRUE(AddCommandToList(env, std::move(command), {nullptr, &pre, nullptr, nullptr}, nullptr, nullptr, nullptr));
	EXPECT_TRUE(without_section->ini_line == L"set by the parser");
	EXPECT_EQ(env.finalised_commands.size(), 2u);
}

int main()
{
	TestExplicitListTakesTheCommandAlone();
	TestSensibleListBeatsPreAndPost();
	TestPreAndPostShareOneCommand();
	TestMissingPostListIsSkipped();
	TestIniLineIsSetBeforeFinalise();
	TestIniLineWithoutValueOrSection();
	return 0;
}
