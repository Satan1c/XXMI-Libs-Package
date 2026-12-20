#include "Core/Commands/ScriptCommands.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const wchar_t *const section = L"CommandListTest";

struct Lists {
	ScriptProgram explicit_list, pre, post;

	CommandListTargets Targets(const bool explicit_chosen = false)
	{
		return {explicit_chosen ? &explicit_list : nullptr, nullptr, &pre, &post};
	}
};

bool Parse(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const wchar_t *key,
		const std::wstring &value, const bool explicit_chosen = false)
{
	return ParseFixedKeywordCommand(section, key, value, lists.Targets(explicit_chosen), env, factory);
}

template <typename Command>
bool IsCommand(const ScriptProgram &list, const size_t index)
{
	return list.commands.size() > index && dynamic_cast<Command *>(list.commands[index].get()) != nullptr;
}

}

static void TestSkipGoesToThePreListOnly()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"handling", L"skip"));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(IsCommand<SkipCommand>(lists.pre, 0));
	EXPECT_TRUE(lists.post.commands.empty());
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] handling = skip");
	EXPECT_EQ(env.finalised_commands.size(), 1u);
}

static void TestSkipHonoursAnExplicitList()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"handling", L"skip", true));
	EXPECT_TRUE(IsCommand<SkipCommand>(lists.explicit_list, 0));
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestAbortGoesToBothLists()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"handling", L"abort"));
	EXPECT_TRUE(IsCommand<AbortCommand>(lists.pre, 0));
	EXPECT_TRUE(IsCommand<AbortCommand>(lists.post, 0));
	EXPECT_TRUE(lists.pre.commands[0] == lists.post.commands[0]);
}

static void TestAbortHonoursAnExplicitList()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"handling", L"abort", true));
	EXPECT_TRUE(IsCommand<AbortCommand>(lists.explicit_list, 0));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestHandlingNeedsItsKeyAndAKnownValue()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"handling", L"other"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"handling", L"Skip"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"other", L"skip"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"other", L"abort"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestOverlayIsCreatedWithItsSection()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"special", L"draw_3dmigoto_overlay"));
	EXPECT_EQ(factory.overlay_sections.size(), 1u);
	EXPECT_TRUE(factory.overlay_sections[0] == section);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.post.commands.empty());
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] special = draw_3dmigoto_overlay");
}

static void TestSpecialNeedsItsKeyAndValue()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"special", L"something_else"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"other", L"draw_3dmigoto_overlay"));
	EXPECT_TRUE(factory.overlay_sections.empty());
}

static void TestInitialTexturesMatchOnTheValueWhateverTheKey()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"anything", L"snapshotinitialtextures"));
	EXPECT_TRUE(Parse(env, factory, lists, L"other", L"restoreinitialtextures"));
	EXPECT_EQ(factory.snapshots, 1);
	EXPECT_EQ(factory.restores, 1);
	EXPECT_EQ(lists.pre.commands.size(), 2u);
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestInitialTexturesHonourAnExplicitList()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(Parse(env, factory, lists, L"x", L"snapshotinitialtextures", true));
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestOtherLinesAreLeftAlone()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Parse(env, factory, lists, L"draw", L"auto"));
	EXPECT_TRUE(!Parse(env, factory, lists, L"x", L"snapshotinitialtexturesx"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(env.finalised_commands.empty());
}

int main()
{
	TestSkipGoesToThePreListOnly();
	TestSkipHonoursAnExplicitList();
	TestAbortGoesToBothLists();
	TestAbortHonoursAnExplicitList();
	TestHandlingNeedsItsKeyAndAKnownValue();
	TestOverlayIsCreatedWithItsSection();
	TestSpecialNeedsItsKeyAndValue();
	TestInitialTexturesMatchOnTheValueWhateverTheKey();
	TestInitialTexturesHonourAnExplicitList();
	TestOtherLinesAreLeftAlone();

	return 0;
}
