// The operand keywords that carry a suffix: indexed scissor sides, DXGI formats and bind flags.
#include "../../Script/Commands/OperandTokenParse.h"
#include "tests/test_support.h"

using namespace xxmi;

static constexpr unsigned scissor_count = 16;

static void TestScissorSideAndIndex()
{
	ScissorToken token;

	EXPECT_TRUE(ParseScissorToken(L"scissor0_top", scissor_count, &token));
	EXPECT_EQ(token.index, 0u);
	EXPECT_TRUE(token.side == ScissorSide::Top);

	EXPECT_TRUE(ParseScissorToken(L"scissor15_bottom", scissor_count, &token));
	EXPECT_EQ(token.index, 15u);
	EXPECT_TRUE(token.side == ScissorSide::Bottom);

	EXPECT_TRUE(ParseScissorToken(L"scissor3_left", scissor_count, &token));
	EXPECT_TRUE(token.side == ScissorSide::Left);

	EXPECT_TRUE(ParseScissorToken(L"scissor3_right", scissor_count, &token));
	EXPECT_TRUE(token.side == ScissorSide::Right);
}

static void TestScissorRejectsWhatIsNotIndexedOrInRange()
{
	ScissorToken token;

	EXPECT_TRUE(!ParseScissorToken(L"scissor16_top", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor_top", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor0top", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor0_middle", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor0_", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor0_Top", scissor_count, &token));
	EXPECT_TRUE(!ParseScissorToken(L"scissor1_top", 1, &token));
}

static void TestDxgiFormatKeywordIsItsNumericCode()
{
	float value = 0;

	EXPECT_TRUE(ParseConstantKeyword(L"dxgi_format_r8g8b8a8_unorm", &value));
	EXPECT_EQ(value, 28.0f);

	EXPECT_TRUE(ParseConstantKeyword(L"dxgi_format_r32g32b32a32_float", &value));
	EXPECT_EQ(value, 2.0f);
}

static void TestDxgiFormatKeywordRejectsUnknownNamesAndNumbers()
{
	float value = -5;

	EXPECT_TRUE(!ParseConstantKeyword(L"dxgi_format_nothing", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"dxgi_format_28", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"dxgi_format_r", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"dxgi_format_", &value));
	EXPECT_EQ(value, -5.0f);
}

static void TestBindKeywordIsItsFlagValue()
{
	float value = 0;

	EXPECT_TRUE(ParseConstantKeyword(L"d3d11_bind_vertex_buffer", &value));
	EXPECT_EQ(value, 1.0f);

	EXPECT_TRUE(ParseConstantKeyword(L"d3d11_bind_unordered_access", &value));
	EXPECT_EQ(value, 128.0f);
}

static void TestBindKeywordRejectsUnknownFlagsAndOtherPrefixes()
{
	float value = -5;

	EXPECT_TRUE(!ParseConstantKeyword(L"d3d11_bind_nonsense", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"d3d11_bind_", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"d3d11_bind", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"d3d12_bind_vertex_buffer", &value));
	EXPECT_TRUE(!ParseConstantKeyword(L"rt_width", &value));
	EXPECT_EQ(value, -5.0f);
}

int main()
{
	TestScissorSideAndIndex();
	TestScissorRejectsWhatIsNotIndexedOrInRange();
	TestDxgiFormatKeywordIsItsNumericCode();
	TestDxgiFormatKeywordRejectsUnknownNamesAndNumbers();
	TestBindKeywordIsItsFlagValue();
	TestBindKeywordRejectsUnknownFlagsAndOtherPrefixes();
	return 0;
}
