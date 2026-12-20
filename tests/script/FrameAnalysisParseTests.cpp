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
	ScriptProgram explicit_list, pre, post;

	CommandListTargets Targets(const bool explicit_chosen = false)
	{
		return {explicit_chosen ? &explicit_list : nullptr, nullptr, &pre, &post};
	}
};

}

static void TestOptionsAreParsedAndUnknownWordsWarn()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(ParseFrameAnalysisOptionsCommand(section, L"analyse_options", L"dump_rt bogus", lists.Targets(), env, factory));
	EXPECT_EQ(factory.analysis_options.size(), 1u);
	EXPECT_EQ(static_cast<int>(factory.analysis_options[0].options), static_cast<int>(FrameAnalysisOptions::DUMP_RT));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: bogus\n");
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestDumpTargetIsTheUnrecognisedWord()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(ParseFrameAnalysisDumpCommand(section, L"dump", L"dump_rt ps-t0", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(factory.analysis_dumps.size(), 1u);
	EXPECT_EQ(static_cast<int>(factory.analysis_dumps[0].options), static_cast<int>(FrameAnalysisOptions::DUMP_RT));
	EXPECT_TRUE(factory.analysis_dumps[0].target_name == L"[CommandListTest]-ps-t0");
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestReservedCharactersAreReplaced()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.resources[L"resourcefoo"];

	EXPECT_TRUE(ParseFrameAnalysisDumpCommand(L"Sec:tion*", L"dump", L"resourcefoo", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_TRUE(factory.analysis_dumps[0].target_name == L"[Sec_tion_]-resourcefoo");
}

static void TestDumpRejections()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"];

	EXPECT_TRUE(!ParseFrameAnalysisDumpCommand(section, L"dump", L"dump_rt", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_TRUE(!ParseFrameAnalysisDumpCommand(section, L"dump", L"dump_rt resourcemissing", &ini_namespace, lists.Targets(), env, factory));

	EXPECT_TRUE(!ParseFrameAnalysisDumpCommand(section, L"dump", L"poolfoo", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"dump needs a pool element or a pool range: poolfoo\n");
	EXPECT_TRUE(factory.analysis_dumps.empty() && lists.pre.commands.empty());
}

int main()
{
	TestOptionsAreParsedAndUnknownWordsWarn();
	TestDumpTargetIsTheUnrecognisedWord();
	TestReservedCharactersAreReplaced();
	TestDumpRejections();
	return 0;
}
