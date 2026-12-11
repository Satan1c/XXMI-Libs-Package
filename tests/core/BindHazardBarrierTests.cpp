// tests/core/BindHazardBarrierTests.cpp
#include "../../Core/BindHazardBarrier.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

int main()
{
	// Flow-control prefixes:
	EXPECT_TRUE(IsBindHazardBarrier(L"x", L"if 1"));
	EXPECT_TRUE(IsBindHazardBarrier(L"x", L"elif 1"));
	EXPECT_TRUE(IsBindHazardBarrier(L"x", L"else if 1"));
	// Exact else/endif:
	EXPECT_TRUE(IsBindHazardBarrier(L"x", L"else"));
	EXPECT_TRUE(IsBindHazardBarrier(L"x", L"endif"));
	// Command-list runners: the KEY decides, not the line content:
	EXPECT_TRUE(IsBindHazardBarrier(L"run", L"anything"));
	EXPECT_TRUE(IsBindHazardBarrier(L"run", L""));
	EXPECT_TRUE(IsBindHazardBarrier(L"checktextureoverride", L"anything"));
	// Ordinary commands are not barriers:
	EXPECT_FALSE(IsBindHazardBarrier(L"set", L"foo = 1"));
	// A line that merely CONTAINS a prefix is not a barrier (anchored match):
	EXPECT_FALSE(IsBindHazardBarrier(L"x", L"verify if 1"));

	return 0;
}
