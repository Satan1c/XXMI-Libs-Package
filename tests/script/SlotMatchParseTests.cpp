// The -> Match member: argument parsing through the resource target parser, filter lookup and warnings.
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring mod_namespace = L"mod";

bool Parse(RecordingParseEnvironment &env, const std::wstring &text, ParsedResourceTarget *out, bool is_source = true)
{
	return ParseResourceTarget(text.c_str(), is_source, &mod_namespace, nullptr, true, false, env, out);
}

bool HasWarning(const RecordingParseEnvironment &env, const wchar_t *part)
{
	for (const RecordedWarning &warning : env.warnings) {
		if (warning.message.find(part) != std::wstring::npos)
			return true;
	}

	return false;
}

// Stands for the real target operand, which the D3D11 backend registers.
std::shared_ptr<OperandNode> ResolveSlotOperand(const std::wstring &token, const OperandLookupScope &)
{
	if (token != L"ps-t0")
		return nullptr;

	return std::make_shared<ConstantNode>(1.0f);
}

const ParsedSlotMatch &MatchOf(const ParsedResourceTarget &target)
{
	EXPECT_TRUE(target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH);
	EXPECT_TRUE(target.member_args[0].match != nullptr);

	return *target.member_args[0].match;
}

// The index each FILTER node holds, in tree order.
std::vector<uint32_t> FilterNodeIndices(const ParsedSlotMatch &match)
{
	std::vector<uint32_t> indices;

	for (const core::SlotMatchNode &node : match.tree.nodes) {
		if (node.op == core::SlotMatchOp::FILTER)
			indices.push_back(node.a);
	}

	return indices;
}

// Every FILTER node must index the filter that its name resolved to, not just any slot of the vector.
void ExpectNodesIndexNamedFilters(RecordingParseEnvironment &env, const ParsedSlotMatch &match,
		const std::vector<std::wstring> &names)
{
	const std::vector<uint32_t> indices = FilterNodeIndices(match);

	EXPECT_EQ(indices.size(), names.size());

	for (size_t i = 0; i < indices.size() && i < names.size(); ++i) {
		EXPECT_TRUE(indices[i] < match.filters.size());

		if (indices[i] < match.filters.size())
			EXPECT_TRUE(match.filters[indices[i]] == &env.filters[names[i]]);
	}
}

}

static void TestFiltersAndHashes()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	env.filters[L"filterb"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filtera | filterb)", &target));
	EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::SHADER_RESOURCE);
	EXPECT_EQ(MatchOf(target).tree.nodes.size(), 3u);
	EXPECT_EQ(MatchOf(target).filters.size(), 2u);
	EXPECT_TRUE(MatchOf(target).filters[0] == &env.filters[L"filtera"]);
	EXPECT_TRUE(MatchOf(target).filters[1] == &env.filters[L"filterb"]);

	ParsedResourceTarget hashes;
	EXPECT_TRUE(Parse(env, L"ps-t0->match(cafe86c8 | 70bde1e2)", &hashes));
	EXPECT_EQ(MatchOf(hashes).tree.nodes.size(), 3u);
	EXPECT_TRUE(MatchOf(hashes).filters.empty());
	EXPECT_TRUE(env.warnings.empty());
}

// The first pushes grow the filter vector, so each one used to hand out an index taken from an iterator of the old buffer.
static void TestFilterNodesIndexTheirFilters()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	env.filters[L"filterb"];
	ParsedResourceTarget one;
	ParsedResourceTarget two;
	ParsedResourceTarget again;
	ParsedResourceTarget mixed;

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filtera)", &one));
	ExpectNodesIndexNamedFilters(env, MatchOf(one), { L"filtera" });
	EXPECT_EQ(FilterNodeIndices(MatchOf(one)), (std::vector<uint32_t>{ 0 }));

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filterb | filtera)", &two));
	ExpectNodesIndexNamedFilters(env, MatchOf(two), { L"filterb", L"filtera" });
	EXPECT_EQ(FilterNodeIndices(MatchOf(two)), (std::vector<uint32_t>{ 0, 1 }));

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filtera & filterb & filtera)", &again));
	ExpectNodesIndexNamedFilters(env, MatchOf(again), { L"filtera", L"filterb", L"filtera" });
	EXPECT_EQ(FilterNodeIndices(MatchOf(again)), (std::vector<uint32_t>{ 0, 1, 0 }));

	EXPECT_TRUE(Parse(env, L"ps-t0->match(cafe86c8 | filterb)", &mixed));
	ExpectNodesIndexNamedFilters(env, MatchOf(mixed), { L"filterb" });
	EXPECT_EQ(FilterNodeIndices(MatchOf(mixed)), (std::vector<uint32_t>{ 0 }));
}

// 40 distinct filters make the vector reallocate several times, with and without spare capacity.
static void TestManyFiltersKeepTheirIndices()
{
	constexpr size_t filter_count = 40;
	RecordingParseEnvironment env;
	std::vector<std::wstring> names;
	std::wstring text = L"ps-t0->match(";

	for (size_t i = 0; i < filter_count; ++i) {
		names.push_back(L"filter" + std::to_wstring(i));
		env.filters[names.back()];
		text += (i ? L" | " : L"") + names.back();
	}

	ParsedResourceTarget target;
	EXPECT_TRUE(Parse(env, text + L")", &target));
	EXPECT_EQ(MatchOf(target).filters.size(), filter_count);
	ExpectNodesIndexNamedFilters(env, MatchOf(target), names);

	std::vector<uint32_t> expected;

	for (size_t i = 0; i < filter_count; ++i)
		expected.push_back(static_cast<uint32_t>(i));

	EXPECT_EQ(FilterNodeIndices(MatchOf(target)), expected);
}

static void TestNestedParentheses()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	env.filters[L"filterb"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"vb0->match((filtera | cafe86c8) & ~filterb)", &target));
	EXPECT_EQ(MatchOf(target).tree.nodes.size(), 6u);
	EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::VERTEX_BUFFER);

	ParsedResourceTarget deep;
	EXPECT_TRUE(Parse(env, L"vb0->match(((filtera)))", &deep));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestFilterIsStoredOnce()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filtera & ~filtera | filtera)", &target));
	EXPECT_EQ(MatchOf(target).filters.size(), 1u);
}

static void TestNamespacedFilterWins()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	env.filters[L"filter\\mod\\a"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"ps-t0->match(filtera)", &target));
	EXPECT_TRUE(MatchOf(target).filters[0] == &env.filters[L"filter\\mod\\a"]);
}

static void TestEverySlotKind()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	env.resources[L"resourcefoo"];
	env.pools[L"poolfoo"];

	const wchar_t *targets[] = {
		L"vs-t3", L"hs-t0", L"ds-t0", L"gs-t0", L"ps-t0", L"cs-t0", L"ps-t[$i]", L"vs-cb1", L"cs-u1", L"ps-u1", L"o0", L"od",
		L"vb0", L"ib", L"so1", L"resourcefoo", L"poolfoo[0]", L"poolfoo[$i]",
	};

	for (const wchar_t *text : targets) {
		ParsedResourceTarget target;
		EXPECT_TRUE(Parse(env, std::wstring(text) + L"->match(filtera)", &target));
		EXPECT_EQ(MatchOf(target).tree.nodes.size(), 1u);
	}

	EXPECT_TRUE(env.warnings.empty());
}

static void TestFilterDeclaredLaterIsFoundAtLookup()
{
	RecordingParseEnvironment env;
	ParsedResourceTarget before;

	EXPECT_TRUE(!Parse(env, L"ps-t0->match(filterlate)", &before));
	EXPECT_TRUE(HasWarning(env, L"Unknown filter: filterlate"));

	env.filters[L"filterlate"];
	ParsedResourceTarget after;
	EXPECT_TRUE(Parse(env, L"ps-t0->match(filterlate)", &after));
}

static void TestErrorsWarnAndReject()
{
	const wchar_t *bad[] = {
		L"ps-t0->match()", L"ps-t0->match(1234)", L"ps-t0->match(filtera |)", L"ps-t0->match(nosuch)",
		L"ps-t0->match(filtera filtera)", L"ps-t0->match(1.5)",
	};

	for (const wchar_t *text : bad) {
		RecordingParseEnvironment env;
		env.filters[L"filtera"];
		ParsedResourceTarget target;

		EXPECT_TRUE(!Parse(env, text, &target));
		EXPECT_FALSE(env.warnings.empty());
	}
}

// Unbalanced parentheses are rejected before the argument is read, with a warning of their own.
static void TestUnbalancedParenthesesAreRejected()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	ParsedResourceTarget open;
	ParsedResourceTarget close;

	EXPECT_TRUE(!Parse(env, L"ps-t0->match((filtera)", &open));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(HasWarning(env, L"Unbalanced parentheses in target `ps-t0->match((filtera)`"));

	EXPECT_TRUE(!Parse(env, L"ps-t0->match(filtera))", &close));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(HasWarning(env, L"Unbalanced parentheses in target `ps-t0->match(filtera))`"));
}

// A warning names the section, the namespace and the ini line while the host is parsing one.
static void TestWarningsNameTheLine()
{
	const std::wstring line = L"ps-t1 = ps-t0->match(nosuch)";
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	ParsedResourceTarget target;
	env.SetLine(L"CommandListFoo", &line);

	EXPECT_TRUE(!Parse(env, L"ps-t0->match(nosuch)", &target));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(HasWarning(env, L"  [CommandListFoo] @ [mod]\n  line: ps-t1 = ps-t0->match(nosuch)\n"));

	env.warnings.clear();
	EXPECT_TRUE(!Parse(env, L"ps-t0->match((nosuch)", &target));
	EXPECT_TRUE(HasWarning(env, L"\n - [CommandListFoo] @ [mod]\n   ps-t1 = ps-t0->match(nosuch)\n"));

	env.warnings.clear();
	EXPECT_TRUE(Parse(env, L"null->match(filtera)", &target));
	EXPECT_TRUE(HasWarning(env, L"\n - [CommandListFoo] @ [mod]\n"));

	env.SetLine(nullptr, nullptr);
	env.warnings.clear();
	EXPECT_TRUE(!Parse(env, L"ps-t0->match(nosuch)", &target));
	EXPECT_TRUE(!HasWarning(env, L"line: "));
}

static void TestNumberErrorMessage()
{
	RecordingParseEnvironment env;
	ParsedResourceTarget target;

	EXPECT_TRUE(!Parse(env, L"ps-t0->match(1234)", &target));
	EXPECT_TRUE(HasWarning(env, L"8 hex digits"));
}

static void TestNullWarnsButParses()
{
	RecordingParseEnvironment env;
	env.filters[L"filtera"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"null->match(filtera)", &target));
	EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::EMPTY);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(HasWarning(env, L"null"));
}

static void TestOtherMembersAreUnchanged()
{
	RecordingParseEnvironment env;
	env.resources[L"resourcefoo"];

	ParsedResourceTarget region;
	EXPECT_TRUE(Parse(env, L"resourcefoo->region(16, 32)", &region));
	EXPECT_TRUE(region.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION);
	EXPECT_TRUE(region.member_args[0].expression != nullptr);
	EXPECT_TRUE(region.member_args[1].expression != nullptr);

	ParsedResourceTarget size;
	EXPECT_TRUE(Parse(env, L"vb0->size", &size));
	EXPECT_TRUE(size.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_SIZE);
}

// A slot inside the index brackets is a pool index expression, not a Match call.
static void TestPoolSlotIndexIsUnchanged()
{
	RecordingParseEnvironment env;
	env.operands.add_resolver(OperandStage::Target, ResolveSlotOperand);
	env.pools[L"poolfoo"];
	ParsedResourceTarget target;

	EXPECT_TRUE(Parse(env, L"poolfoo[ps-t0]", &target));
	EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(target.pool_dynamic_index != nullptr);
	EXPECT_TRUE(target.spec.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE_MATCH);
	EXPECT_TRUE(target.member_args[0].match == nullptr);
	EXPECT_TRUE(env.warnings.empty());
}

int main()
{
	TestFiltersAndHashes();
	TestFilterNodesIndexTheirFilters();
	TestManyFiltersKeepTheirIndices();
	TestNestedParentheses();
	TestFilterIsStoredOnce();
	TestNamespacedFilterWins();
	TestEverySlotKind();
	TestFilterDeclaredLaterIsFoundAtLookup();
	TestErrorsWarnAndReject();
	TestUnbalancedParenthesesAreRejected();
	TestWarningsNameTheLine();
	TestNumberErrorMessage();
	TestNullWarnsButParses();
	TestOtherMembersAreUnchanged();
	TestPoolSlotIndexIsUnchanged();
	return 0;
}
