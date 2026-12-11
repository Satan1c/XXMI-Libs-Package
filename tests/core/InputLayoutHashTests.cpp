// tests/core/InputLayoutHashTests.cpp
#include "../../Core/InputLayoutHash.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	InputElementDesc pos = { "POSITION", 0, 35 /*R32G32B32_FLOAT*/, 0, 0, 0 /*per-vertex*/, 0 };
	InputElementDesc uv  = { "TEXCOORD", 0, 35, 0, 12, 0, 0 };
	InputElementDesc elements[] = { pos, uv };

	uint64_t h1 = CalculateInputLayoutHash(elements, 2, nullptr, 0);
	uint64_t h2 = CalculateInputLayoutHash(elements, 2, nullptr, 0);
	EXPECT_EQ(h1, h2); // deterministic
	EXPECT_TRUE(h1 != 0);

	// Semantic-name case normalization: "position" and "POSITION" hash equal:
	InputElementDesc pos_lower = { "position", 0, 35, 0, 0, 0, 0 };
	InputElementDesc elements_lower[] = { pos_lower, uv };
	EXPECT_EQ(CalculateInputLayoutHash(elements_lower, 2, nullptr, 0), h1);

	// A different semantic changes the hash:
	InputElementDesc pos_color = { "COLOR", 0, 35, 0, 0, 0, 0 };
	InputElementDesc elements_color[] = { pos_color, uv };
	EXPECT_TRUE(CalculateInputLayoutHash(elements_color, 2, nullptr, 0) != h1);

	// A signature changes only the high 32 bits:
	const char sig[] = "sig";
	uint64_t h5 = CalculateInputLayoutHash(elements, 2, sig, sizeof(sig));
	EXPECT_TRUE((h5 >> 32) != 0);
	EXPECT_EQ(h5 & 0xFFFFFFFFull, h1 & 0xFFFFFFFFull); // layout half unchanged

	// Zero elements is a valid (degenerate) input:
	(void)CalculateInputLayoutHash(nullptr, 0, nullptr, 0);

	return 0;
}
