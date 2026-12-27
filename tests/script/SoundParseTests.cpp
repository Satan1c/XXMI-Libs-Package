#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>
#include <utility>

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

bool Play(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &value)
{
	return ParsePlaySoundCommand(section, L"play", value, &ini_namespace, lists.Targets(), env, factory);
}

void AddSound(RecordingParseEnvironment &env, const std::wstring &key, const bool overlaps = false)
{
	env.sounds[key].name = key;
	if (overlaps)
		env.overlapping_sounds.insert(key);
}

bool Stop(RecordingParseEnvironment &env, RecordingCommandFactory &factory, Lists &lists, const std::wstring &value)
{
	return ParseStopSoundCommand(section, L"stop", value, &ini_namespace, lists.Targets(), env, factory);
}

void AddPools(RecordingParseEnvironment &env)
{
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.pools[L"poolf"].name = L"PoolF";
	env.filter_pools.insert(L"poolf");
	env.filters[L"filtera"].name = L"FilterA";
}

}

static void TestPlayFindsSoundByName()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(Play(env, factory, lists, L"soundfoo"));
	EXPECT_EQ(factory.sound_plays.size(), 1u);
	EXPECT_TRUE(factory.sound_plays[0].target.sound == &env.sounds[L"soundfoo"]);
	EXPECT_TRUE(!factory.sound_plays[0].start_ms);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.post.commands.empty());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestNamespacedSoundWins()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");
	AddSound(env, L"sound\\mod\\foo");

	EXPECT_TRUE(Play(env, factory, lists, L"soundfoo"));
	EXPECT_TRUE(factory.sound_plays[0].target.sound == &env.sounds[L"sound\\mod\\foo"]);
}

static void TestStartOffsetIsParsed()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(Play(env, factory, lists, L"soundfoo, $x * 2"));
	EXPECT_TRUE(factory.sound_plays[0].start_ms != nullptr);
	EXPECT_EQ(EvaluateParsed(*factory.sound_plays[0].start_ms), 4.0f);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestNegativeStartOffsetsAreParsed()
{
	const std::pair<const wchar_t *, float> offsets[] = {
		{L"soundfoo, -1800", -1800.0f},
		{L"soundfoo, -1234.567", -1234.567f},
		{L"soundfoo, -$x", -2.0f},
		{L"soundfoo, $x - 1800", -1798.0f},
		{L"soundfoo, -($x * 900)", -1800.0f},
		{L"soundfoo, -900 * $x", -1800.0f},
	};

	for (const auto &[value, expected] : offsets) {
		RecordingParseEnvironment env;
		RecordingCommandFactory factory;
		Lists lists;
		AddSound(env, L"soundfoo");

		EXPECT_TRUE(Play(env, factory, lists, value));
		EXPECT_EQ(EvaluateParsed(*factory.sound_plays[0].start_ms), expected);
		EXPECT_TRUE(env.warnings.empty());
	}
}

static void TestOffsetOnOverlappingSoundWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo", true);

	EXPECT_TRUE(Play(env, factory, lists, L"soundfoo, 100"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"An overlapping sound cannot be started part way in\n - [CommandListTest] play\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
}

static void TestUnknownSoundWarnsAndRejects()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!Play(env, factory, lists, L"SoundMissing"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Unknown sound \"SoundMissing\"\n - [CommandListTest] play\n");
	EXPECT_TRUE(factory.sound_plays.empty());
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestUnparsableOffsetRejects()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(!Play(env, factory, lists, L"soundfoo, ???"));
	EXPECT_TRUE(factory.sound_plays.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
}

static void TestTrailingTextIsASyntaxError()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(!Play(env, factory, lists, L"soundfoo extra"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].monospace);
	EXPECT_TRUE(factory.sound_plays.empty());
}

static void TestExplicitListTakesTheCommandAlone()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(ParsePlaySoundCommand(section, L"play", L"soundfoo", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_TRUE(ParseStopSoundCommand(section, L"stop", L"soundfoo", &ini_namespace, lists.Targets(true), env, factory));
	EXPECT_EQ(lists.explicit_list.commands.size(), 2u);
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestStopFindsSoundOnTheWholeValue()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddSound(env, L"soundfoo");

	EXPECT_TRUE(ParseStopSoundCommand(section, L"stop", L"soundfoo", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(factory.sound_stops.size(), 1u);
	EXPECT_TRUE(factory.sound_stops[0].target.sound == &env.sounds[L"soundfoo"]);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.post.commands.empty());
}

static void TestStopUnknownSoundWarns()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	EXPECT_TRUE(!ParseStopSoundCommand(section, L"stop", L"soundmissing", &ini_namespace, lists.Targets(), env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Unknown sound \"soundmissing\"\n - [CommandListTest] stop\n");
	EXPECT_TRUE(factory.sound_stops.empty());
}

static void TestPlayAndStopTakeAPoolElement()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddPools(env);

	EXPECT_TRUE(Play(env, factory, lists, L"poolfoo[$i + 1], $x * 2"));
	EXPECT_TRUE(Stop(env, factory, lists, L"poolfoo[$i + 1]"));
	EXPECT_EQ(lists.pre.commands.size(), 2u);

	const PlaySoundSpec &play = factory.sound_plays[0];
	EXPECT_TRUE(play.target.sound == nullptr);
	EXPECT_TRUE(play.target.element->pool == &env.pools[L"poolfoo"]);
	EXPECT_EQ(EvaluateParsed(*play.target.element->pool_dynamic_index), 4.0f);
	EXPECT_EQ(EvaluateParsed(*play.start_ms), 4.0f);

	EXPECT_EQ(EvaluateParsed(*factory.sound_stops[0].target.element->pool_dynamic_index), 4.0f);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPlayAndStopTakeAFilterPoolEntry()
{
	for (const wchar_t *target : {L"poolf[filtera]", L"poolf->match(ps-t0)"}) {
		RecordingParseEnvironment env;
		RecordingCommandFactory factory;
		Lists lists;
		AddPools(env);

		EXPECT_TRUE(Play(env, factory, lists, target));
		EXPECT_TRUE(Stop(env, factory, lists, target));
		EXPECT_TRUE(factory.sound_plays[0].target.element->pool == &env.pools[L"poolf"]);
		EXPECT_TRUE(env.warnings.empty());
	}
}

static void TestTargetsThatAreNoElementStayUnknownSounds()
{
	for (const wchar_t *target : {L"poolfoo", L"poolbar[$i]", L"poolbar[*]", L"$poolfoo[$i]", L"ps-t0"}) {
		RecordingParseEnvironment env;
		RecordingCommandFactory factory;
		Lists lists;
		AddPools(env);

		EXPECT_TRUE(!Play(env, factory, lists, target));
		EXPECT_TRUE(!Stop(env, factory, lists, target));
		EXPECT_EQ(env.warnings.size(), 2u);
		EXPECT_TRUE(env.warnings[0].message == L"Unknown sound \"" + std::wstring(target) + L"\"\n - [CommandListTest] play\n");
		EXPECT_TRUE(lists.pre.commands.empty());
	}
}

static void TestStopTakesARange()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddPools(env);

	EXPECT_TRUE(Stop(env, factory, lists, L"poolfoo[$i:$x + 5]"));
	EXPECT_TRUE(Stop(env, factory, lists, L"poolfoo[*]"));
	EXPECT_EQ(lists.pre.commands.size(), 2u);
	EXPECT_TRUE(env.warnings.empty());

	const ParsedSoundTarget &range = factory.sound_stops[0].target;
	EXPECT_TRUE(range.NamesRange());
	EXPECT_TRUE(range.element->pool == &env.pools[L"poolfoo"]);
	EXPECT_EQ(EvaluateParsed(*range.element->range_start), 3.0f);
	EXPECT_EQ(EvaluateParsed(*range.element->range_end), 7.0f);

	EXPECT_TRUE(factory.sound_stops[1].target.NamesRange());
}

static void TestPlayRefusesARange()
{
	for (const wchar_t *value : {L"poolfoo[*]", L"poolfoo[$i:$x]", L"poolfoo[0:3], -2000"}) {
		RecordingParseEnvironment env;
		RecordingCommandFactory factory;
		Lists lists;
		AddPools(env);

		EXPECT_TRUE(Play(env, factory, lists, value));
		EXPECT_EQ(env.warnings.size(), 1u);
		EXPECT_TRUE(env.warnings[0].message.find(L"not a range of pool PoolFoo") != std::wstring::npos);
		EXPECT_TRUE(factory.sound_plays.empty());
		EXPECT_TRUE(lists.pre.commands.empty());
	}
}

// The pool's own warning says what is wrong, so the line gets no second one.
static void TestABadFilterKeyWarnsOnce()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	AddPools(env);

	EXPECT_TRUE(!Play(env, factory, lists, L"poolf[$i]"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message.find(L"keyed by filters") != std::wstring::npos);
}

int main()
{
	TestPlayFindsSoundByName();
	TestNamespacedSoundWins();
	TestStartOffsetIsParsed();
	TestNegativeStartOffsetsAreParsed();
	TestOffsetOnOverlappingSoundWarns();
	TestUnknownSoundWarnsAndRejects();
	TestUnparsableOffsetRejects();
	TestTrailingTextIsASyntaxError();
	TestExplicitListTakesTheCommandAlone();
	TestStopFindsSoundOnTheWholeValue();
	TestStopUnknownSoundWarns();
	TestPlayAndStopTakeAPoolElement();
	TestPlayAndStopTakeAFilterPoolEntry();
	TestTargetsThatAreNoElementStayUnknownSounds();
	TestStopTakesARange();
	TestPlayRefusesARange();
	TestABadFilterKeyWarnsOnce();

	return 0;
}
