// Lists, ranges, exclusions and hash lists, with a plain number as the term syntax.
#include "Core/FilterMatch.h"
#include "Core/FuzzyMatch.h"
#include "tests/test_support.h"

#include <climits>
#include <string>

using namespace xxmi::core;

namespace {

const FuzzyResourceDesc kDesc;
const FuzzyResolution kResolution;

// Terms are decimal numbers or names for a few formats, with an optional operator.
const auto ParseNumberTerm = [](const std::wstring_view term, FuzzyMatch &out, std::wstring &error)
{
	std::wstring_view text = term;
	out.op = FuzzyMatchOp::EQUAL;

	const struct { std::wstring_view prefix; FuzzyMatchOp op; } operators[] = {
		{L"<=", FuzzyMatchOp::LESS_EQUAL}, {L">=", FuzzyMatchOp::GREATER_EQUAL}, {L"<", FuzzyMatchOp::LESS},
		{L">", FuzzyMatchOp::GREATER}, {L"=", FuzzyMatchOp::EQUAL}, {L"!", FuzzyMatchOp::NOT_EQUAL},
	};
	for (const auto &candidate : operators) {
		if (text.substr(0, candidate.prefix.size()) == candidate.prefix) {
			out.op = candidate.op;
			text.remove_prefix(candidate.prefix.size());
			break;
		}
	}

	while (!text.empty() && text.front() == L' ')
		text.remove_prefix(1);

	if (text == L"BC7") {
		out.val = 98;
		return true;
	}
	if (text == L"BC7_SRGB") {
		out.val = 99;
		return true;
	}

	uint64_t value = 0;
	if (text.empty() || text.size() > 10)
		return error = L"bad number", false;
	for (const wchar_t c : text) {
		if (c < L'0' || c > L'9')
			return error = L"bad number", false;
		value = value * 10 + static_cast<uint64_t>(c - L'0');
	}
	if (value > UINT_MAX)
		return error = L"too large", false;

	out.val = static_cast<uint32_t>(value);
	return true;
};

FuzzyMatch Parse(const wchar_t *text, const FuzzyListKind kind = FuzzyListKind::NUMBER, const bool expect_ok = true)
{
	FuzzyMatch match;
	std::wstring error;
	EXPECT_TRUE(ParseFuzzyList(text, kind, ParseNumberTerm, match, error) == expect_ok);
	if (!expect_ok) {
		EXPECT_TRUE(match.op == FuzzyMatchOp::NEVER);
		EXPECT_FALSE(error.empty());
	}
	return match;
}

bool Matches(const FuzzyMatch &match, const uint32_t value)
{
	return match.matches(value, kDesc, kResolution) && match.matches_uint(value);
}

void ExpectMatchesOnly(const wchar_t *text, std::initializer_list<uint32_t> inside, std::initializer_list<uint32_t> outside)
{
	const FuzzyMatch match = Parse(text);
	for (const uint32_t value : inside)
		EXPECT_TRUE(Matches(match, value));
	for (const uint32_t value : outside)
		EXPECT_FALSE(Matches(match, value));
}

}

static void TestListSyntaxDetection()
{
	EXPECT_FALSE(HasListSyntax(L"256"));
	EXPECT_FALSE(HasListSyntax(L">= width * 2 / 3"));
	EXPECT_TRUE(HasListSyntax(L"1 | 2"));
	EXPECT_TRUE(HasListSyntax(L"1 & 2"));
	EXPECT_TRUE(HasListSyntax(L"1:2"));
}

static void TestAlternatives()
{
	ExpectMatchesOnly(L"256 | 512 | 1024", {256, 512, 1024}, {0, 255, 257, 2048});
	ExpectMatchesOnly(L"256|512", {256, 512}, {1});
	ExpectMatchesOnly(L"  256  |  512  ", {256, 512}, {1});
	ExpectMatchesOnly(L"\t256\t|\t512", {256, 512}, {1});
	ExpectMatchesOnly(L"< 10 | > 100", {0, 9, 101}, {10, 50, 100});
}

// Reloading an ini parses the same text again; it must reuse the pooled expression instead of adding one.
static void TestEqualExpressionsShareOneEntry()
{
	const FuzzyMatch first = Parse(L"256 | 512");
	const FuzzyMatch again = Parse(L"256 | 512");
	const FuzzyMatch spaced = Parse(L"  256|512  ");
	const FuzzyMatch other = Parse(L"256 | 1024");

	EXPECT_TRUE(first.expression != nullptr);
	EXPECT_TRUE(first.expression == again.expression);
	EXPECT_TRUE(first.expression == spaced.expression);
	EXPECT_TRUE(first.expression != other.expression);
}

// A FuzzyMatch keeps a bare pointer into the pool, so a growing pool must not move or change the entries it handed out.
static void TestEntriesStayPutWhilePoolGrows()
{
	const FuzzyMatch first = Parse(L"7001 | 7002");
	const FuzzyExpression snapshot = *first.expression;

	for (uint32_t i = 0; i < 2000; ++i) {
		const FuzzyMatch grown = Parse((std::to_wstring(10000 + i) + L" | 9000").c_str());
		EXPECT_TRUE(grown.expression != first.expression);
	}

	EXPECT_TRUE(Parse(L"7001 | 7002").expression == first.expression);
	EXPECT_TRUE(*first.expression == snapshot);
	EXPECT_TRUE(Matches(first, 7002));
}

static void TestBounds()
{
	ExpectMatchesOnly(L">= 256 & <= 1024", {256, 700, 1024}, {255, 1025});
	ExpectMatchesOnly(L">256&<1024", {257, 1023}, {256, 1024});
	ExpectMatchesOnly(L">= 1 & <= 9 & !5", {1, 4, 6, 9}, {0, 5, 10});
}

static void TestRanges()
{
	ExpectMatchesOnly(L"256:1024", {256, 512, 1024}, {255, 1025});
	ExpectMatchesOnly(L" 256 : 1024 ", {256, 1024}, {255, 1025});
	ExpectMatchesOnly(L"5:5", {5}, {4, 6});
	ExpectMatchesOnly(L"0:10", {0, 10}, {11});
	ExpectMatchesOnly(L"256:1024 | 4096", {256, 1024, 4096}, {255, 1025, 4095, 4097});
	ExpectMatchesOnly(L"1:3 | 7:9", {1, 3, 7, 9}, {0, 4, 6, 10});
	ExpectMatchesOnly(L"256:2048 & !1024", {256, 1023, 1025, 2048}, {255, 1024, 2049});
}

static void TestNegatedRange()
{
	ExpectMatchesOnly(L"!10:20", {9, 21, 0}, {10, 15, 20});
	ExpectMatchesOnly(L"0:100 & !10:20", {0, 9, 21, 100}, {10, 15, 20, 101});
}

static void TestPrecedence()
{
	// "&" binds tighter than "|": 1 | (>5 & <8) | 20.
	ExpectMatchesOnly(L"1 | > 5 & < 8 | 20", {1, 6, 7, 20}, {0, 2, 5, 8, 19});
	ExpectMatchesOnly(L"> 5 & < 8 | 20", {6, 7, 20}, {5, 8});
}

static void TestHashesAbove32BitSign()
{
	// 0x80000000 and above must not turn negative anywhere on the way.
	ExpectMatchesOnly(L"2147483648 | 4294967295", {0x80000000u, 0xffffffffu}, {0x7fffffffu});
	ExpectMatchesOnly(L"2147483648:4294967295", {0x80000000u, 0xfffffff0u, 0xffffffffu}, {0x7fffffffu});
	ExpectMatchesOnly(L">= 2147483648 & <= 4294967294", {0x80000001u}, {0x7fffffffu, 0xffffffffu});
}

static void TestSingleTermStaysPlain()
{
	// A single plain term does not allocate an expression: the old matcher is used as it is.
	const FuzzyMatch plain = Parse(L"256");
	EXPECT_TRUE(plain.op == FuzzyMatchOp::EQUAL);
	EXPECT_TRUE(plain.expression == nullptr);
	EXPECT_EQ(plain.val, 256u);

	const FuzzyMatch bound = Parse(L">= 256");
	EXPECT_TRUE(bound.op == FuzzyMatchOp::GREATER_EQUAL);
	EXPECT_TRUE(bound.expression == nullptr);

	const FuzzyMatch exclusion = Parse(L"!256");
	EXPECT_TRUE(exclusion.op == FuzzyMatchOp::NOT_EQUAL);
	EXPECT_TRUE(exclusion.expression == nullptr);

	EXPECT_TRUE(Parse(L"1 | 2").op == FuzzyMatchOp::EXPRESSION);
	EXPECT_TRUE(Parse(L"1:2").op == FuzzyMatchOp::EXPRESSION);
}

static void TestErrorsMatchNothing()
{
	const wchar_t *const bad[] = {
		L"1024:256", L"1 | | 2", L"| 1", L"1 |", L"1 & & 2", L"1 :", L": 5", L"1:2:3", L"abc | 1",
		L"1 | x", L">= 1:5", L"1:>= 5", L"!", L"1 | ",
	};
	for (const wchar_t *text : bad) {
		const FuzzyMatch match = Parse(text, FuzzyListKind::NUMBER, false);
		for (const uint32_t value : {0u, 1u, 2u, 5u, 256u, 1024u, 0xffffffffu})
			EXPECT_FALSE(Matches(match, value));
	}

	std::wstring error;
	FuzzyMatch match;
	EXPECT_FALSE(ParseFuzzyList(L"1024:256", FuzzyListKind::NUMBER, ParseNumberTerm, match, error));
	EXPECT_TRUE(error.find(L"empty") != std::wstring::npos);
}

static void TestNames()
{
	const FuzzyMatch list = Parse(L"BC7 | BC7_SRGB", FuzzyListKind::NAME);
	EXPECT_TRUE(Matches(list, 98));
	EXPECT_TRUE(Matches(list, 99));
	EXPECT_FALSE(Matches(list, 28));

	const FuzzyMatch exclusion = Parse(L"!BC7", FuzzyListKind::NAME);
	EXPECT_TRUE(exclusion.op == FuzzyMatchOp::NOT_EQUAL);
	EXPECT_TRUE(Matches(exclusion, 99));
	EXPECT_FALSE(Matches(exclusion, 98));

	const FuzzyMatch both = Parse(L"!BC7 & !BC7_SRGB", FuzzyListKind::NAME);
	EXPECT_FALSE(Matches(both, 98));
	EXPECT_FALSE(Matches(both, 99));
	EXPECT_TRUE(Matches(both, 28));

	Parse(L"BC7:BC7_SRGB", FuzzyListKind::NAME, false);
	Parse(L"BC7 | | BC7_SRGB", FuzzyListKind::NAME, false);
}

static void TestFlagAlternatives()
{
	const FuzzyMatch list = Parse(L"8 | 40", FuzzyListKind::FLAGS);
	EXPECT_TRUE(Matches(list, 8));
	EXPECT_TRUE(Matches(list, 40));
	EXPECT_FALSE(Matches(list, 32));

	Parse(L"8 & 40", FuzzyListKind::FLAGS, false);
	Parse(L"8:40", FuzzyListKind::FLAGS, false);
}

static void TestFieldOperandsInExpressions()
{
	// A term that reads a resource field is ignored for draw calls, negated or not.
	FuzzyMatch match;
	std::wstring error;
	const auto width_callable = [](const std::wstring_view, FuzzyMatch &out, std::wstring &) {
		out.op = FuzzyMatchOp::EQUAL;
		out.rhs_type1 = FuzzyMatchOperandType::WIDTH;
		return true;
	};
	const FuzzyTermParser width_term = width_callable;
	EXPECT_TRUE(ParseFuzzyList(L"a | b", FuzzyListKind::NAME, width_term, match, error));

	FuzzyResourceDesc desc;
	desc.Width = 512;
	EXPECT_TRUE(match.matches(512, desc, kResolution));
	EXPECT_FALSE(match.matches(511, desc, kResolution));
	EXPECT_FALSE(match.matches_uint(512));
}

static void TestExactValues()
{
	std::vector<uint32_t> values;
	EXPECT_TRUE(Parse(L"256").exact_values(values));
	EXPECT_EQ(values.size(), size_t(1));
	EXPECT_EQ(values[0], 256u);

	values.clear();
	EXPECT_TRUE(Parse(L"7 | 3 | 7").exact_values(values));
	EXPECT_EQ(values.size(), size_t(2));
	EXPECT_EQ(values[0], 3u);
	EXPECT_EQ(values[1], 7u);

	values.clear();
	EXPECT_FALSE(Parse(L">= 3").exact_values(values));
	EXPECT_FALSE(Parse(L"1 | >= 3").exact_values(values));
	EXPECT_FALSE(Parse(L"1:3").exact_values(values));
	EXPECT_FALSE(Parse(L"1 & 2").exact_values(values));
	EXPECT_FALSE(FuzzyMatch().exact_values(values));
	EXPECT_TRUE(values.empty());
}

static void TestDrawCallMatch()
{
	DrawCallMatch match;
	DrawCallCounts counts;
	counts.IndexCount = 300;

	EXPECT_TRUE(match.matches_draw(&counts));
	EXPECT_TRUE(match.matches_draw(nullptr));

	match.has_draw_context_match = true;
	match.match_index_count = Parse(L"100 | 300");
	EXPECT_TRUE(match.matches_draw(&counts));
	EXPECT_FALSE(match.matches_draw(nullptr));

	counts.IndexCount = 301;
	EXPECT_FALSE(match.matches_draw(&counts));
}

static void TestHashList()
{
	std::vector<uint64_t> hashes;
	std::wstring error;

	EXPECT_TRUE(ParseHashList(L"deadbeef", 8, hashes, error));
	EXPECT_EQ(hashes.size(), size_t(1));
	EXPECT_EQ(hashes[0], uint64_t(0xdeadbeef));

	EXPECT_TRUE(ParseHashList(L" 80000000 | FFFFFFFF | 0x1234 ", 8, hashes, error));
	EXPECT_EQ(hashes.size(), size_t(3));
	EXPECT_EQ(hashes[0], uint64_t(0x80000000));
	EXPECT_EQ(hashes[1], uint64_t(0xffffffff));
	EXPECT_EQ(hashes[2], uint64_t(0x1234));

	EXPECT_TRUE(ParseHashList(L"ffffffffffffffff | 1363895a02495a04", 16, hashes, error));
	EXPECT_EQ(hashes[0], uint64_t(0xffffffffffffffff));
	EXPECT_EQ(hashes[1], uint64_t(0x1363895a02495a04));

	EXPECT_FALSE(ParseHashList(L"123456789", 8, hashes, error));
	EXPECT_FALSE(ParseHashList(L"xyz", 8, hashes, error));
	EXPECT_FALSE(ParseHashList(L"1 | | 2", 8, hashes, error));
	EXPECT_FALSE(ParseHashList(L"", 8, hashes, error));
	EXPECT_FALSE(ParseHashList(L"1 |", 8, hashes, error));
}

int main()
{
	TestListSyntaxDetection();
	TestAlternatives();
	TestEqualExpressionsShareOneEntry();
	TestEntriesStayPutWhilePoolGrows();
	TestBounds();
	TestRanges();
	TestNegatedRange();
	TestPrecedence();
	TestHashesAbove32BitSign();
	TestSingleTermStaysPlain();
	TestErrorsMatchNothing();
	TestNames();
	TestFlagAlternatives();
	TestFieldOperandsInExpressions();
	TestExactValues();
	TestDrawCallMatch();
	TestHashList();
	return 0;
}
