#include "Script/Commands/CommandParsers.h"
#include "Script/Ini/IniSettings.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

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

}

static void TestRunLooksUpTheListCaseInsensitively()
{
	RecordingParseEnvironment env;
	Lists lists;
	env.command_lists[L"commandlistfoo"];

	EXPECT_TRUE(ParseRunCommandListCommand(section, L"run", L"CommandListFoo", &ini_namespace, lists.Targets(), env));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_EQ(lists.post.commands.size(), 1u);
	EXPECT_TRUE(!ParseRunCommandListCommand(section, L"run", L"commandlistbar", &ini_namespace, lists.Targets(), env));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
}

static void TestNamespacedListWins()
{
	RecordingParseEnvironment env;

	env.command_lists[L"commandlistfoo"];
	env.command_lists[L"commandlist\\mod\\foo"];

	EXPECT_TRUE(FindExplicitCommandList(env, L"CommandListFoo", &ini_namespace) == &env.command_lists[L"commandlist\\mod\\foo"]);
	EXPECT_TRUE(FindExplicitCommandList(env, L"commandlistfoo", nullptr) == &env.command_lists[L"commandlistfoo"]);
}

static void TestCopyBetweenLists()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.command_lists[L"commandlistdst"];
	env.command_lists[L"commandlistsrc"];

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"ref commandlistsrc", &ini_namespace,
			lists.Targets(), env, factory));
	EXPECT_TRUE(factory.command_list_copies[0].dst == &env.command_lists[L"commandlistdst"]);
	EXPECT_TRUE(factory.command_list_copies[0].src == &env.command_lists[L"commandlistsrc"]);
	EXPECT_TRUE(env.command_lists[L"commandlistdst"].command_list.runtime_populated);
	EXPECT_TRUE(env.command_lists[L"commandlistdst"].post_command_list.runtime_populated);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestOnlyNullCopiesNothing()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.command_lists[L"commandlistdst"];

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"null", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_TRUE(factory.command_list_copies[0].src == nullptr);

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"ref null", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_TRUE(factory.command_list_copies[1].src == nullptr);
	EXPECT_TRUE(env.warnings.empty());

	for (const wchar_t *source : { L"", L"ref", L"other", L"ref other", L"nullify" })
		EXPECT_TRUE(!ParseCopyCommandListCommand(section, L"commandlistdst", source, &ini_namespace, lists.Targets(), env, factory));

	EXPECT_EQ(factory.command_list_copies.size(), 2u);
}

static void TestInvalidSourceOptionsWarn()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.command_lists[L"commandlistdst"];
	env.command_lists[L"commandlistsrc"];

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"mono commandlistsrc", &ini_namespace,
			lists.Targets(), env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"CommandList copy source contains invalid options: \"commandlistdst = mono commandlistsrc\"\n"
			L" - [CommandListTest] @ [mod]\n");
}

static void TestUnknownListsAreRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.command_lists[L"commandlistdst"];

	EXPECT_TRUE(!ParseCopyCommandListCommand(section, L"commandlistdst", L"commandlistmissing", &ini_namespace,
			lists.Targets(), env, factory));
	EXPECT_TRUE(!ParseCopyCommandListCommand(section, L"commandlistnodst", L"null", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_TRUE(factory.command_list_copies.empty() && lists.pre.commands.empty());
}

static void TestForeignNamespaceMustBeEmpty()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	auto &dst = env.command_lists[L"commandlistdst"];
	env.command_lists[L"commandlistsrc"];
	env.section_namespaces[L"commandlistdst"] = L"other";

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"commandlistsrc", &ini_namespace, lists.Targets(), env, factory));

	dst.command_list.commands.push_back(std::make_shared<NoopCommand>());
	EXPECT_TRUE(!ParseCopyCommandListCommand(section, L"commandlistdst", L"commandlistsrc", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message.find(L"Overriding non-empty CommandList from different namespace is not allowed") == 0);

	env.section_namespaces[L"commandlistdst"] = ini_namespace;
	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlistdst", L"commandlistsrc", &ini_namespace, lists.Targets(), env, factory));
}

static void TestForeignListNotParsedYetCountsAsFilled()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	static IniSections sections;
	SetIniSettingsSections(sections);
	env.command_lists[L"commandlist\\other\\dst"];
	env.command_lists[L"commandlistsrc"];
	env.section_namespaces[L"commandlist\\other\\dst"] = L"other";

	sections[L"CommandList\\other\\Dst"];
	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlist\\other\\dst", L"commandlistsrc", &ini_namespace,
			lists.Targets(), env, factory));

	sections[L"CommandList\\other\\Dst"].kv_vec.emplace_back(L"run", L"CommandListOther", L"", L"other");
	EXPECT_TRUE(!ParseCopyCommandListCommand(section, L"commandlist\\other\\dst", L"commandlistsrc", &ini_namespace,
			lists.Targets(), env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);

	EXPECT_TRUE(ParseCopyCommandListCommand(section, L"commandlist\\other\\dst", L"null", &ini_namespace,
			lists.Targets(), env, factory));
}

int main()
{
	TestRunLooksUpTheListCaseInsensitively();
	TestNamespacedListWins();
	TestCopyBetweenLists();
	TestOnlyNullCopiesNothing();
	TestInvalidSourceOptionsWarn();
	TestUnknownListsAreRejected();
	TestForeignNamespaceMustBeEmpty();
	TestForeignListNotParsedYetCountsAsFilled();
	return 0;
}
