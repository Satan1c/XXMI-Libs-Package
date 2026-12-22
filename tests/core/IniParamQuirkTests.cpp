// IniParam parsing divergences from the original swscanf_s-based parser, pinned exactly
#include "Core/Values.h"
#include "tests/test_support.h"

using namespace xxmi::core;

int main()
{
	IniParamRef ref;

	// x-7: the ORIGINAL parser
	// (swscanf_s %u) accepted a signed index and produced idx -7;
	// Core's digit-only loop REJECTS it. Decision (a):
	// pin Core's rejection as the contract.
	// A future re-sync with the original must flip this test deliberately:
	EXPECT_FALSE(ParseIniParamName(L"x-7", &ref));

	// Bare component after leading skips (the ParseIniParamName branch in Values.h):
	EXPECT_FALSE(ParseIniParamName(L"x+", &ref));
	EXPECT_FALSE(ParseIniParamName(L"x  ", &ref));
	EXPECT_FALSE(ParseIniParamName(L"x\t", &ref));

	// scanf %u parity: "x  +  7" rejected (Core has no skip-then-sign path):
	EXPECT_FALSE(ParseIniParamName(L"x  +  7", &ref));

	// Index wrap at 32 bits: 2^31 stored as (int)0x80000000 == INT_MIN:
	EXPECT_TRUE(ParseIniParamName(L"x2147483648", &ref));
	EXPECT_EQ(ref.idx, static_cast<int>(0x80000000u));
	// 2^32 + 7 wraps to 7:
	EXPECT_TRUE(ParseIniParamName(L"x4294967303", &ref));
	EXPECT_EQ(ref.idx, 7);

	// Uppercase component letters are accepted (FromChar maps X/Y/Z/W):
	EXPECT_TRUE(ParseIniParamName(L"X7", &ref));
	EXPECT_EQ(ref.idx, 7);
	EXPECT_EQ(ref.component, IniParamComponent::Type::X);
	EXPECT_EQ(ref.chr(), 'x'); // chr() normalizes to lowercase

	return 0;
}
