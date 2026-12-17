#include "../../Core/State/CoreState.h"
#include "../../Script/Commands/CheckTextureOverrideParse.h"
#include "../../Script/Commands/PresetParse.h"
#include "../../Script/Commands/ResetLimitsParse.h"
#include "RecordingCommandFactory.h"
#include "RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

struct Lists {
	ScriptProgram explicit_list, pre, post;

	CommandListTargets Targets(bool explicit_chosen = false)
	{
		return {explicit_chosen ? &explicit_list : nullptr, nullptr, &pre, &post};
	}
};

}

static void TestTextureOverrideTargetAndLists()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(ParseCheckTextureOverrideCommand(section, L"checktextureoverride", L"ps-t0", &ini_namespace, lists.Targets(),
			env, factory));
	EXPECT_EQ(factory.texture_override_checks.size(), 1u);
	EXPECT_TRUE(!factory.texture_override_checks[0].run_pre_and_post_together);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_EQ(lists.post.commands.size(), 1u);
	EXPECT_TRUE(core_state().config.implicit_post_checktextureoverride_used);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] checktextureoverride = ps-t0");
}

static void TestExplicitListRunsBothListsTogether()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	core_state().config.implicit_post_checktextureoverride_used = false;

	EXPECT_TRUE(ParseCheckTextureOverrideCommand(section, L"checktextureoverride", L"ps-t0", &ini_namespace,
			lists.Targets(true), env, factory));
	EXPECT_TRUE(factory.texture_override_checks[0].run_pre_and_post_together);
	EXPECT_EQ(lists.explicit_list.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(!core_state().config.implicit_post_checktextureoverride_used);
}

static void TestWholePoolIsRejected()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.pools[L"poolfoo"];

	EXPECT_TRUE(!ParseCheckTextureOverrideCommand(section, L"checktextureoverride", L"poolfoo", &ini_namespace, lists.Targets(),
			env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"checktextureoverride needs a pool element or a pool range: poolfoo\n");
	EXPECT_TRUE(factory.texture_override_checks.empty() && lists.pre.commands.empty());

	EXPECT_TRUE(ParseCheckTextureOverrideCommand(section, L"checktextureoverride", L"poolfoo[$a:$b]", &ini_namespace,
			lists.Targets(), env, factory));
}

static void TestPresetSpellings()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	env.presets[L"presetfoo"];
	env.presets[L"foo"];
	env.presets[L"preset\\mod\\bar"];

	EXPECT_TRUE(ParsePresetCommand(section, L"preset", L"foo", &ini_namespace, lists.Targets(), false, env, factory));
	EXPECT_TRUE(factory.presets[0].preset == &env.presets[L"presetfoo"]);

	EXPECT_TRUE(ParsePresetCommand(section, L"exclude_preset", L"bar", &ini_namespace, lists.Targets(), true, env, factory));
	EXPECT_TRUE(factory.presets[1].preset == &env.presets[L"preset\\mod\\bar"]);
	EXPECT_TRUE(factory.presets[1].exclude);

	env.presets.erase(L"presetfoo");
	EXPECT_TRUE(ParsePresetCommand(section, L"preset", L"foo", &ini_namespace, lists.Targets(), false, env, factory));
	EXPECT_TRUE(factory.presets[2].preset == &env.presets[L"foo"]);

	EXPECT_TRUE(!ParsePresetCommand(section, L"preset", L"missing", &ini_namespace, lists.Targets(), false, env, factory));
	EXPECT_EQ(lists.pre.commands.size(), 3u);
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestResetLimitsResolvesCounters()
{
	RecordingParseEnvironment env;
	Lists lists;
	env.resources[L"resourcefoo"];
	env.shaders[L"customshaderbar"];

	EXPECT_TRUE(ParseResetPerFrameLimitsCommand(section, L"reset_per_frame_limits", L"resourcefoo", &ini_namespace,
			lists.Targets(), env));
	EXPECT_TRUE(ParseResetPerFrameLimitsCommand(section, L"reset_per_frame_limits", L"customshaderbar", &ini_namespace,
			lists.Targets(), env));
	EXPECT_EQ(lists.pre.commands.size(), 2u);
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestResetLimitsRejectsUnknownNamesOnly()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(!ParseResetPerFrameLimitsCommand(section, L"reset_per_frame_limits", L"resourcemissing", &ini_namespace,
			lists.Targets(), env));
	EXPECT_TRUE(!ParseResetPerFrameLimitsCommand(section, L"reset_per_frame_limits", L"builtincustomshadermissing",
			&ini_namespace, lists.Targets(), env));
	EXPECT_TRUE(lists.pre.commands.empty());

	EXPECT_TRUE(ParseResetPerFrameLimitsCommand(section, L"reset_per_frame_limits", L"anything", &ini_namespace,
			lists.Targets(), env));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
}

int main()
{
	TestTextureOverrideTargetAndLists();
	TestExplicitListRunsBothListsTogether();
	TestWholePoolIsRejected();
	TestPresetSpellings();
	TestResetLimitsResolvesCounters();
	TestResetLimitsRejectsUnknownNamesOnly();
	return 0;
}
