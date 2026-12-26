#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

bool Parse(RecordingParseEnvironment &env, const std::wstring &text, const bool is_source, ParsedFilterTarget *out,
		const std::wstring *ns = &ini_namespace)
{
	return ParseFilterTarget(text.c_str(), is_source, ns, nullptr, env, out);
}

bool ParseLine(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &key,
		const std::wstring &value)
{
	return ParseFilterTargetDirective(section, key.c_str(), value, &ini_namespace, nullptr, env, factory) != nullptr;
}

void AddFilters(RecordingParseEnvironment &env)
{
	env.filters[L"filterone"].name = L"One";
	env.filters[L"filtertwo"].name = L"Two";
}

}

static void TestNullIsSourceOnly()
{
	RecordingParseEnvironment env;
	AddFilters(env);

	ParsedFilterTarget source;
	EXPECT_TRUE(Parse(env, L"null", true, &source));
	EXPECT_TRUE(source.type == ResourceFilterTargetType::EMPTY);
	EXPECT_TRUE(source.filter == nullptr);

	ParsedFilterTarget upper;
	EXPECT_TRUE(Parse(env, L"NuLl", true, &upper));
	EXPECT_TRUE(upper.type == ResourceFilterTargetType::EMPTY);

	ParsedFilterTarget destination;
	EXPECT_TRUE(!Parse(env, L"null", false, &destination));
	EXPECT_TRUE(destination.type == ResourceFilterTargetType::INVALID);
}

static void TestFilterAndMembers()
{
	RecordingParseEnvironment env;
	AddFilters(env);

	ParsedFilterTarget plain;
	EXPECT_TRUE(Parse(env, L"FilterOne", false, &plain) == false);
	EXPECT_TRUE(Parse(env, L"filterone", false, &plain));
	EXPECT_TRUE(plain.type == ResourceFilterTargetType::FILTER);
	EXPECT_TRUE(plain.evaluation_mode == ResourceFilterTargetEvaluationMode::INVALID);
	EXPECT_TRUE(plain.filter == &env.filters[L"filterone"]);

	ParsedFilterTarget identity;
	EXPECT_TRUE(Parse(env, L"@filtertwo", true, &identity));
	EXPECT_TRUE(identity.evaluation_mode == ResourceFilterTargetEvaluationMode::FILTER_IDENTITY);
	EXPECT_TRUE(identity.filter == &env.filters[L"filtertwo"]);

	ParsedFilterTarget format;
	EXPECT_TRUE(Parse(env, L"filterone->format", true, &format));
	EXPECT_TRUE(format.evaluation_mode == ResourceFilterTargetEvaluationMode::FORMAT);
	EXPECT_TRUE(format.filter == &env.filters[L"filterone"]);

	ParsedFilterTarget confidence;
	EXPECT_TRUE(Parse(env, L"filtertwo->confidence", true, &confidence));
	EXPECT_TRUE(confidence.evaluation_mode == ResourceFilterTargetEvaluationMode::CONFIDENCE);
	EXPECT_TRUE(confidence.type == ResourceFilterTargetType::FILTER);
}

static void TestNamespacedLookupWins()
{
	RecordingParseEnvironment env;
	AddFilters(env);
	env.filters[L"filter\\mod\\one"].name = L"Namespaced";

	ParsedFilterTarget found;
	EXPECT_TRUE(Parse(env, L"filterone", false, &found));
	EXPECT_TRUE(found.filter == &env.filters[L"filter\\mod\\one"]);

	ParsedFilterTarget other_namespace;
	const std::wstring other = L"other";
	EXPECT_TRUE(Parse(env, L"filterone", false, &other_namespace, &other));
	EXPECT_TRUE(other_namespace.filter == &env.filters[L"filterone"]);
}

static void TestRejectedTargets()
{
	RecordingParseEnvironment env;
	AddFilters(env);

	const wchar_t *rejected[] = {L"", L"filter", L"filterx", L"notafilter", L"filterone->bogus", L"@", L"@filter"};
	for (const wchar_t *text : rejected) {
		ParsedFilterTarget out;
		EXPECT_TRUE(!Parse(env, text, true, &out));
		EXPECT_TRUE(out.type == ResourceFilterTargetType::INVALID);
		EXPECT_TRUE(out.filter == nullptr);
	}

	// What was recognised before the lookup failed stays, as the old in-place parse left it.
	ParsedFilterTarget identity;
	EXPECT_TRUE(!Parse(env, L"@filtermissing", true, &identity));
	EXPECT_TRUE(identity.evaluation_mode == ResourceFilterTargetEvaluationMode::FILTER_IDENTITY);
	EXPECT_TRUE(identity.type == ResourceFilterTargetType::INVALID);

	EXPECT_TRUE(env.warnings.empty());
}

static void TestFilterCopyLines()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddFilters(env);

	EXPECT_TRUE(ParseLine(env, factory, L"filterone", L"null"));
	EXPECT_EQ(factory.filter_copies.size(), 1u);
	EXPECT_TRUE(factory.filter_copies[0].src.type == ResourceFilterTargetType::EMPTY);
	EXPECT_TRUE(factory.filter_copies[0].dst.filter == &env.filters[L"filterone"]);
	EXPECT_TRUE(factory.filter_copies[0].options == ResourceCopyOptions::REFERENCE);

	EXPECT_TRUE(ParseLine(env, factory, L"filterone", L"filtertwo"));
	EXPECT_TRUE(factory.filter_copies[1].src.filter == &env.filters[L"filtertwo"]);
	EXPECT_TRUE(factory.filter_copies[1].options == ResourceCopyOptions::REFERENCE);

	EXPECT_TRUE(ParseLine(env, factory, L"filterone", L"ref filtertwo"));
	EXPECT_EQ(factory.filter_copies.size(), 3u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestFilterCopyRejectedQuietly()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddFilters(env);

	EXPECT_TRUE(!ParseLine(env, factory, L"bogus", L"null"));
	EXPECT_TRUE(!ParseLine(env, factory, L"filterone", L"bogus"));
	EXPECT_TRUE(!ParseLine(env, factory, L"filterone->format", L"filtertwo"));
	EXPECT_TRUE(!ParseLine(env, factory, L"filterone", L"@filtertwo"));
	EXPECT_TRUE(!ParseLine(env, factory, L"null", L"filtertwo"));
	EXPECT_TRUE(factory.filter_copies.empty());
}

static void TestFilterCopyWarnsAboutDeepCopy()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddFilters(env);

	EXPECT_TRUE(!ParseLine(env, factory, L"filterone", L"copy filtertwo"));
	EXPECT_TRUE(!ParseLine(env, factory, L"filterone", L"copy_desc filtertwo"));
	EXPECT_TRUE(!ParseLine(env, factory, L"filterone", L"copy null"));
	EXPECT_TRUE(factory.filter_copies.empty());

	EXPECT_EQ(env.warnings.size(), 3u);
	EXPECT_TRUE(env.warnings[0].message
			== L"WIP: Filter `copy` is not supported (`One = copy Two`)\n - [CommandListTest] @[mod]\n");
	EXPECT_TRUE(env.warnings[1].message
			== L"WIP: Filter `copy_desc` is not supported (`One = copy_desc Two`)\n - [CommandListTest] @[mod]\n");
	EXPECT_TRUE(env.warnings[2].message
			== L"WIP: Filter `copy` is not supported (`One = copy null`)\n - [CommandListTest] @[mod]\n");
}

static void TestFilterCopyUnknownOptions()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddFilters(env);

	EXPECT_TRUE(ParseLine(env, factory, L"filterone", L"filtertwo bogus1 bogus2 bogus3"));
	EXPECT_EQ(factory.filter_copies.size(), 1u);
	EXPECT_EQ(env.warnings.size(), 4u);
	EXPECT_TRUE(env.warnings[0].message == L"WARNING: Unknown option: bogus1\n");
	EXPECT_TRUE(env.warnings[2].message == L"WARNING: Unknown option: bogus3\n");
	EXPECT_TRUE(env.warnings[3].message
			== L"Filter copy source contains invalid options: \"filterone = filtertwo bogus1 bogus2 bogus3\"\n - [CommandListTest] @ [mod]\n");
}

int main()
{
	TestNullIsSourceOnly();
	TestFilterAndMembers();
	TestNamespacedLookupWins();
	TestRejectedTargets();
	TestFilterCopyLines();
	TestFilterCopyRejectedQuietly();
	TestFilterCopyWarnsAboutDeepCopy();
	TestFilterCopyUnknownOptions();
	return 0;
}
