// tests/core/InputLayoutHashTests.cpp
#include "../../Core/InputLayoutHash.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	constexpr InputElementDesc pos = { .SemanticName = "POSITION", .SemanticIndex = 0, .Format = 35 /*R32G32B32_FLOAT*/, .InputSlot = 0, .AlignedByteOffset = 0, .InputSlotClass = 0 /*per-vertex*/, .InstanceDataStepRate = 0 };
	constexpr InputElementDesc uv  = { .SemanticName = "TEXCOORD", .SemanticIndex = 0, .Format = 35, .InputSlot = 0, .AlignedByteOffset = 12, .InputSlotClass = 0, .InstanceDataStepRate = 0 };
	const InputElementDesc elements[] = { pos, uv };

	const uint64_t h1 = CalculateInputLayoutHash(elements, 2, nullptr, 0);
	const uint64_t h2 = CalculateInputLayoutHash(elements, 2, nullptr, 0);
	EXPECT_EQ(h1, h2); // deterministic
	EXPECT_TRUE(h1 != 0);

	// Semantic-name case normalization: "position" and "POSITION" hash equal:
	constexpr InputElementDesc pos_lower = { .SemanticName = "position", .SemanticIndex = 0, .Format = 35, .InputSlot = 0, .AlignedByteOffset = 0, .InputSlotClass = 0, .InstanceDataStepRate = 0 };
	const InputElementDesc elements_lower[] = { pos_lower, uv };
	EXPECT_EQ(CalculateInputLayoutHash(elements_lower, 2, nullptr, 0), h1);

	// A different semantic changes the hash:
	constexpr InputElementDesc pos_color = { .SemanticName = "COLOR", .SemanticIndex = 0, .Format = 35, .InputSlot = 0, .AlignedByteOffset = 0, .InputSlotClass = 0, .InstanceDataStepRate = 0 };
	const InputElementDesc elements_color[] = { pos_color, uv };
	EXPECT_TRUE(CalculateInputLayoutHash(elements_color, 2, nullptr, 0) != h1);

	// A signature changes only the high 32 bits:
	constexpr char sig[] = "sig";
	const uint64_t h5 = CalculateInputLayoutHash(elements, 2, sig, sizeof(sig));
	EXPECT_TRUE(h5 >> 32 != 0);
	EXPECT_EQ(h5 & 0xFFFFFFFFull, h1 & 0xFFFFFFFFull); // layout half unchanged

	// Zero elements is a valid (degenerate) input:
	(void)CalculateInputLayoutHash(nullptr, 0, nullptr, 0);

	return 0;
}
