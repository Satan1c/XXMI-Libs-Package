// EnumName edge cases: the empty-query matches the FIRST table entry
// (enum_icmp_range returns 0 for len 0, which _wcsnicmp treats as a match),
// and the prefix-vs-whole-string boundary.
#include "../../Graphics/Common/EnumName.h"
#include "tests/test_support.h"

using namespace xxmi;
using namespace xxmi::core;

enum class EdgeFlags {
	INVALID = 0,
	A = 0b001,
	B = 0b010,
	C = 0b100,
};
SENSIBLE_ENUM(EdgeFlags)

static constexpr EnumName_t<const wchar_t*, EdgeFlags> EdgeFlagNames[] = {
	{ .name = L"alpha", .val = EdgeFlags::A },
	{ .name = L"beta", .val = EdgeFlags::B },
	{ .name = L"gamma", .val = EdgeFlags::C },
	{ .name = nullptr, .val = EdgeFlags::INVALID },
};

// Sentinel-less constexpr table: the size-based span API is what lets
// tables drop the { nullptr, INVALID } terminator.
static constexpr EnumName_t<const wchar_t*, EdgeFlags> EdgeFlagNoSentinel[] = {
	{ .name = L"alpha", .val = EdgeFlags::A },
	{ .name = L"beta", .val = EdgeFlags::B },
	{ .name = L"gamma", .val = EdgeFlags::C },
};

int main()
{
	// Empty query matches the FIRST entry (quirk, pinned):
	bool found;
	EXPECT_TRUE(lookup_enum_val(EdgeFlagNames, L"", EdgeFlags::INVALID, &found));
	EXPECT_TRUE(found);
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"", EdgeFlags::INVALID), EdgeFlags::A);

	// Whole-string case-insensitive:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"BETA", EdgeFlags::INVALID), EdgeFlags::B);
	// Mismatched full string misses (not a prefix match):
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, L"betax", EdgeFlags::INVALID), EdgeFlags::INVALID);

	// Prefix path (with the len parameter) uses _wcsnicmp semantics:
	wchar_t prefix[] = L"bet";
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, prefix, 3, EdgeFlags::INVALID), EdgeFlags::B);
	// A prefix longer than the entry misses:
	wchar_t longprefix[] = L"betax";
	EXPECT_EQ(lookup_enum_val(EdgeFlagNames, longprefix, 5, EdgeFlags::INVALID), EdgeFlags::INVALID);

	// Reverse lookup (lookup_enum_name): T3 must be the enum type itself
	// (SENSIBLE_ENUM provides no int == enum-class operator):
	EXPECT_EQ(lookup_enum_name(EdgeFlagNames, EdgeFlags::B), L"beta");
	EXPECT_TRUE(lookup_enum_name(EdgeFlagNames, static_cast<EdgeFlags>(0x200)) == nullptr);

	// Size-based span API on a sentinel-less constexpr table:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"GAMMA", EdgeFlags::INVALID, &found), EdgeFlags::C);
	EXPECT_TRUE(found);
	// Prefix variant with count:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"bet", 3, EdgeFlags::INVALID), EdgeFlags::B);
	// Miss returns the default and clears found:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 3, L"zzz", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	// Count shorter than the table truncates the scan:
	EXPECT_EQ(lookup_enum_val(EdgeFlagNoSentinel, 2, L"gamma", EdgeFlags::INVALID, &found), EdgeFlags::INVALID);
	EXPECT_TRUE(!found);
	// Span reverse lookup:
	EXPECT_EQ(lookup_enum_name(EdgeFlagNoSentinel, 3, EdgeFlags::C), L"gamma");
	EXPECT_TRUE(lookup_enum_name(EdgeFlagNoSentinel, 3, static_cast<EdgeFlags>(0x200)) == nullptr);

	return 0;
}
