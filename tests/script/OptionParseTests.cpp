#include "Script/Commands/ParseEnvironment.h"
#include "Script/Commands/CommandSpecs.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

using namespace xxmi;

static void TestWordsAreOrdered()
{
	RecordingParseEnvironment env;

	const auto options = ParseOptionString(env, ResourceCopyOptionNames, L"copy  UNLESS_NULL mono");

	EXPECT_EQ(static_cast<int>(options), ((ResourceCopyOptions::COPY | ResourceCopyOptions::UNLESS_NULL) | static_cast<int>(ResourceCopyOptions::MONO)));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnknownWordsWarnWithoutASink()
{
	RecordingParseEnvironment env;

	const auto options = ParseOptionString(env, ResourceCopyOptionNames, L"copy nonsense");

	EXPECT_EQ(static_cast<int>(options), (ResourceCopyOptions::COPY | ResourceCopyOptions::INVALID));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: nonsense\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
}

static void TestFirstUnknownWordGoesToTheSink()
{
	RecordingParseEnvironment env;
	std::optional<std::wstring> unrecognised;

	const auto options = ParseOptionString(env, ResourceCopyOptionNames, L"mono target second", &unrecognised);

	EXPECT_TRUE(unrecognised && *unrecognised == L"target");
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: second\n");
	EXPECT_EQ(static_cast<int>(options), (ResourceCopyOptions::MONO | ResourceCopyOptions::INVALID));
}

static void TestNoSinkValueWhenEveryWordIsAnOption()
{
	RecordingParseEnvironment env;
	std::optional<std::wstring> unrecognised = L"stale";

	ParseOptionString(env, ResourceCopyOptionNames, L"mono", &unrecognised);

	EXPECT_TRUE(!unrecognised);
}

static void TestPrefixStopsAtTheFirstUnknownWord()
{
	auto prefix = ParseOptionPrefix(ResourceCopyOptionNames, L"copy mono commandlistfoo bar");

	EXPECT_EQ(static_cast<int>(prefix.options), (ResourceCopyOptions::COPY | ResourceCopyOptions::MONO));
	EXPECT_TRUE(prefix.rest && *prefix.rest == L"commandlistfoo bar");
}

static void TestPrefixOfOnlyOptionsHasNoRest()
{
	const auto prefix = ParseOptionPrefix(ResourceCopyOptionNames, L"copy");

	EXPECT_TRUE(prefix.options == ResourceCopyOptions::COPY);
	EXPECT_TRUE(!prefix.rest);
	EXPECT_TRUE(!ParseOptionPrefix(ResourceCopyOptionNames, L"").rest);
}

int main()
{
	TestWordsAreOrdered();
	TestUnknownWordsWarnWithoutASink();
	TestFirstUnknownWordGoesToTheSink();
	TestNoSinkValueWhenEveryWordIsAnOption();
	TestPrefixStopsAtTheFirstUnknownWord();
	TestPrefixOfOnlyOptionsHasNoRest();
	return 0;
}
