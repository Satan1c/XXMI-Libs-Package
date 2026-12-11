// tests/core/FuzzyMatchTests.cpp
#include "../../Core/FuzzyMatch.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi::core;

static FuzzyResourceDesc make_desc()
{
	FuzzyResourceDesc d;
	d.Usage = 2; // D3D11_USAGE_DEFAULT
	d.BindFlags = 0x08; // D3D11_BIND_SHADER_RESOURCE
	d.Width = 1920;
	d.Height = 1080;
	d.Depth = 1;
	d.ArraySize = 1;
	d.MipLevels = 1;
	d.Format = 28; // DXGI_FORMAT_R8G8B8A8_UNORM
	d.ByteWidth = 1920 * 1080 * 4;
	d.StructureByteStride = 0;
	d.SampleDesc_Count = 1;
	d.SampleDesc_Quality = 0;
	return d;
}

int main()
{
	const FuzzyResourceDesc desc = make_desc();
	const FuzzyResolution res(1920, 1080);

	// --- FuzzyMatch::matches_uint ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::ALWAYS;
		EXPECT_TRUE(m.matches_uint(0));
		EXPECT_TRUE(m.matches_uint(999999));

		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::VALUE;
		m.val = 42;
		EXPECT_TRUE(m.matches_uint(42));
		EXPECT_FALSE(m.matches_uint(43));

		m.op = FuzzyMatchOp::LESS;
		m.val = 100;
		EXPECT_TRUE(m.matches_uint(99));
		EXPECT_FALSE(m.matches_uint(100));

		m.op = FuzzyMatchOp::NOT_EQUAL;
		m.val = 0;
		EXPECT_TRUE(m.matches_uint(1));
		EXPECT_FALSE(m.matches_uint(0));
	}

	// --- FuzzyMatch::matches with desc fields ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::WIDTH;
		m.val = 0;
		m.mask = 0xffffffff;
		EXPECT_TRUE(m.matches(1920, desc, res));
		EXPECT_FALSE(m.matches(1921, desc, res));

		m.rhs_type1 = FuzzyMatchOperandType::HEIGHT;
		EXPECT_TRUE(m.matches(1080, desc, res));

		m.rhs_type1 = FuzzyMatchOperandType::ARRAY;
		EXPECT_TRUE(m.matches(1, desc, res));
	}

	// --- FuzzyMatch::matches with resolution ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::RES_WIDTH;
		m.val = 0;
		m.mask = 0xffffffff;
		EXPECT_TRUE(m.matches(1920, desc, res));
		EXPECT_FALSE(m.matches(1280, desc, res));

		m.rhs_type1 = FuzzyMatchOperandType::RES_HEIGHT;
		EXPECT_TRUE(m.matches(1080, desc, res));
	}

	// --- Resolution -1 -> UINT_MAX conversion ---
	{
		const FuzzyResolution neg_res; // width=-1, height=-1
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::RES_WIDTH;
		m.val = 0;
		m.mask = 0xffffffff;
		// -1 as int -> UINT_MAX as uint32_t
		EXPECT_TRUE(m.matches(0xFFFFFFFFu, desc, neg_res));
		EXPECT_FALSE(m.matches(1920, desc, neg_res));
	}

	// --- Numerator/denominator fraction ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::WIDTH;
		m.val = 0;
		m.mask = 0xffffffff;
		m.numerator = 1;
		m.denominator = 2;
		// 1920 * 1 / 2 = 960
		EXPECT_TRUE(m.matches(960, desc, res));
		EXPECT_FALSE(m.matches(1920, desc, res));
	}

	// --- Mask on flags ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::VALUE;
		m.val = 0x08; // SHADER_RESOURCE bit
		m.mask = 0x0f; // mask to low 4 bits
		// 0x0a & 0x0f = 0x0a, which != 0x08, so false
		EXPECT_FALSE(m.matches(0x0a, desc, res));
		m.val = 0x0a;
		// 0x0a & 0x0f = 0x0a, which == 0x0a, so true
		EXPECT_TRUE(m.matches(0x0a, desc, res));
	}

	// --- Second operand multiplication (RE7 pattern) ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::RES_WIDTH;
		m.rhs_type2 = FuzzyMatchOperandType::RES_HEIGHT;
		m.val = 1;
		m.mask = 0xffffffff;
		// 1920 * 1080 = 2073600
		EXPECT_TRUE(m.matches(2073600, desc, res));
	}

	// --- Zero denominator ---
	{
		FuzzyMatch m;
		m.op = FuzzyMatchOp::EQUAL;
		m.rhs_type1 = FuzzyMatchOperandType::VALUE;
		m.val = 42;
		m.denominator = 0;
		EXPECT_FALSE(m.matches(42, desc, res));
	}

	return 0;
}
