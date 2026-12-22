// The Match(...) argument parser and evaluator: precedence, operand kinds, early stop and errors.
#include "Core/SlotMatch.h"
#include "tests/test_support.h"

#include <set>
#include <string>

using namespace xxmi::core;

namespace {

constexpr uint32_t kFilterA = 0;
constexpr uint32_t kFilterB = 1;
constexpr uint32_t kFilterFace = 2;

bool Resolve(void *, const std::wstring_view name, uint32_t &filter)
{
	if (name == L"a" || name == L"filter.a") { filter = kFilterA; return true; }
	if (name == L"b" || name == L"filter.b") { filter = kFilterB; return true; }
	if (name == L"face" || name == L"cafe86c8x" || name == L"deadbeef0" || name == L"12345678") {
		filter = kFilterFace;
		return true;
	}
	if (name == L"\\mods\\x.ini\\a") { filter = kFilterA; return true; }
	return false;
}

struct Probe {
	std::set<uint32_t> filters;
	std::set<uint32_t> hashes;
	int calls = 0;
};

bool TestLeaf(void *context, const SlotMatchNode &leaf)
{
	Probe *probe = static_cast<Probe *>(context);
	probe->calls++;
	return leaf.op == SlotMatchOp::HASH ? probe->hashes.count(leaf.a) != 0 : probe->filters.count(leaf.a) != 0;
}

bool Parse(const wchar_t *text, SlotMatchTree &tree, SlotMatchError &error)
{
	const SlotMatchResolver resolver{ Resolve, nullptr };
	return ParseSlotMatch(text, resolver, tree, error);
}

bool Eval(const wchar_t *text, Probe &probe, const bool has_resource = true)
{
	SlotMatchTree tree;
	SlotMatchError error;
	EXPECT_TRUE(Parse(text, tree, error));
	const SlotMatchLeaves leaves{ TestLeaf, &probe };
	return EvaluateSlotMatch(tree, has_resource, leaves);
}

std::wstring ErrorOf(const wchar_t *text)
{
	SlotMatchTree tree;
	SlotMatchError error;
	EXPECT_FALSE(Parse(text, tree, error));
	return error.message;
}

bool Contains(const std::wstring &text, const wchar_t *part)
{
	return text.find(part) != std::wstring::npos;
}

} // namespace

static void TestSingleOperands()
{
	Probe probe;
	probe.filters = { kFilterA };
	probe.hashes = { 0xcafe86c8u };

	EXPECT_TRUE(Eval(L"a", probe));
	EXPECT_FALSE(Eval(L"b", probe));
	EXPECT_TRUE(Eval(L"cafe86c8", probe));
	EXPECT_TRUE(Eval(L"0xcafe86c8", probe));
	EXPECT_TRUE(Eval(L"0XCAFE86C8", probe));
	EXPECT_FALSE(Eval(L"70bde1e2", probe));
}

static void TestPrecedence()
{
	Probe probe;
	probe.filters = { kFilterA };

	// a | b & c is a | (b & c): with only a set, both readings differ from (a | b) & c.
	probe.hashes = {};
	EXPECT_TRUE(Eval(L"a | b & 70bde1e2", probe));
	EXPECT_FALSE(Eval(L"(a | b) & 70bde1e2", probe));

	// ^ binds tighter than | and looser than &.
	probe.filters = { kFilterA, kFilterB };
	EXPECT_TRUE(Eval(L"a ^ b | a", probe));
	EXPECT_FALSE(Eval(L"a ^ b", probe));
	probe.filters = { kFilterA };
	EXPECT_TRUE(Eval(L"a ^ a & b", probe));

	// ~ binds tighter than &.
	probe.filters = { kFilterB };
	EXPECT_TRUE(Eval(L"~a & b", probe));
	EXPECT_FALSE(Eval(L"~(a | b)", probe));
	EXPECT_TRUE(Eval(L"!a", probe));
	EXPECT_TRUE(Eval(L"~~b", probe));
}

static void TestMixedOperandsAndParentheses()
{
	Probe probe;
	probe.filters = { kFilterA };
	probe.hashes = { 0xcafe86c8u };

	EXPECT_TRUE(Eval(L"(filter.a | cafe86c8) & ~filter.b", probe));
	probe.filters = { kFilterA, kFilterB };
	EXPECT_FALSE(Eval(L"(filter.a | cafe86c8) & ~filter.b", probe));
	EXPECT_TRUE(Eval(L"((a))", probe));
	EXPECT_TRUE(Eval(L"a|b|cafe86c8", probe));
}

static void TestHighHashes()
{
	Probe probe;
	probe.hashes = { 0xffffffffu, 0x80000000u, 0xdeadbeefu };

	EXPECT_TRUE(Eval(L"ffffffff", probe));
	EXPECT_TRUE(Eval(L"80000000", probe));
	EXPECT_TRUE(Eval(L"0xDEADBEEF", probe));
	EXPECT_FALSE(Eval(L"7fffffff", probe));
}

static void TestNamesThatLookLikeHashes()
{
	Probe probe;
	probe.filters = { kFilterFace };

	EXPECT_TRUE(Eval(L"face", probe));
	EXPECT_TRUE(Eval(L"cafe86c8x", probe));
	EXPECT_TRUE(Eval(L"deadbeef0", probe));

	// Eight hex digits are a hash even though a filter has that name.
	EXPECT_FALSE(Eval(L"12345678", probe));
	probe.hashes = { 0x12345678u };
	EXPECT_TRUE(Eval(L"12345678", probe));
}

static void TestNamespacedName()
{
	Probe probe;
	probe.filters = { kFilterA };
	EXPECT_TRUE(Eval(L"\\mods\\x.ini\\a & ~b", probe));
}

static void TestEarlyStop()
{
	Probe probe;
	probe.filters = { kFilterA };

	EXPECT_TRUE(Eval(L"a | b | cafe86c8", probe));
	EXPECT_EQ(probe.calls, 1);

	probe.calls = 0;
	probe.filters = {};
	EXPECT_FALSE(Eval(L"a & b & cafe86c8", probe));
	EXPECT_EQ(probe.calls, 1);

	probe.calls = 0;
	probe.filters = { kFilterA };
	EXPECT_TRUE(Eval(L"a ^ b", probe));
	EXPECT_EQ(probe.calls, 2);
}

static void TestEmptySlotIsFalse()
{
	Probe probe;

	EXPECT_FALSE(Eval(L"a", probe, false));
	EXPECT_FALSE(Eval(L"~a", probe, false));
	EXPECT_FALSE(Eval(L"~(a | cafe86c8)", probe, false));
	EXPECT_EQ(probe.calls, 0);
}

static void TestErrors()
{
	EXPECT_TRUE(Contains(ErrorOf(L"nosuch"), L"Unknown filter: nosuch"));
	EXPECT_TRUE(Contains(ErrorOf(L"a | nosuch"), L"nosuch"));
	EXPECT_TRUE(Contains(ErrorOf(L"1234"), L"8 hex digits"));
	EXPECT_TRUE(Contains(ErrorOf(L"123456789"), L"8 hex digits"));
	EXPECT_TRUE(Contains(ErrorOf(L"0x1234"), L"8 hex digits"));
	EXPECT_TRUE(Contains(ErrorOf(L"1.5"), L"8 hex digits"));
	EXPECT_TRUE(Contains(ErrorOf(L""), L"Expected"));
	EXPECT_TRUE(Contains(ErrorOf(L"   "), L"Expected"));
	EXPECT_TRUE(Contains(ErrorOf(L"a |"), L"Expected"));
	EXPECT_TRUE(Contains(ErrorOf(L"| a"), L"Expected"));
	EXPECT_TRUE(Contains(ErrorOf(L"a b"), L"Expected an operator"));
	EXPECT_TRUE(Contains(ErrorOf(L"(a"), L"Missing )"));
	EXPECT_TRUE(Contains(ErrorOf(L"a)"), L"Unmatched )"));
	EXPECT_TRUE(Contains(ErrorOf(L"()"), L"Expected"));
	EXPECT_TRUE(Contains(ErrorOf(L"~"), L"Expected"));
}

static void TestErrorPosition()
{
	SlotMatchTree tree;
	SlotMatchError error;

	EXPECT_FALSE(Parse(L"a | nosuch", tree, error));
	EXPECT_EQ(error.position, static_cast<size_t>(4));

	EXPECT_FALSE(Parse(L"a & 1234", tree, error));
	EXPECT_EQ(error.position, static_cast<size_t>(4));
}

static void TestLimits()
{
	std::wstring deep(100, L'(');
	deep += L"a";
	deep += std::wstring(100, L')');
	EXPECT_TRUE(Contains(ErrorOf(deep.c_str()), L"nested too deeply"));

	std::wstring nots(100, L'~');
	nots += L"a";
	EXPECT_TRUE(Contains(ErrorOf(nots.c_str()), L"nested too deeply"));

	std::wstring wide = L"a";
	for (int i = 0; i < 300; i++)
		wide += L" | b";
	EXPECT_TRUE(Contains(ErrorOf(wide.c_str()), L"too long"));
}

static void TestReparseResetsTree()
{
	SlotMatchTree tree;
	SlotMatchError error;

	EXPECT_TRUE(Parse(L"a | b", tree, error));
	EXPECT_TRUE(Parse(L"a", tree, error));
	EXPECT_EQ(tree.nodes.size(), static_cast<size_t>(1));
}

int main()
{
	TestSingleOperands();
	TestPrecedence();
	TestMixedOperandsAndParentheses();
	TestHighHashes();
	TestNamesThatLookLikeHashes();
	TestNamespacedName();
	TestEarlyStop();
	TestEmptySlotIsFalse();
	TestErrors();
	TestErrorPosition();
	TestLimits();
	TestReparseResetsTree();
	return 0;
}
