// tests/core/DrawRegionMathTests.cpp
#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	constexpr DrawCallRange call{ .VertexCount = 100, .IndexCount = 150, .FirstVertex = 10, .FirstIndex = 20 };

	// Offsets:
	EXPECT_EQ(GetVertexBufferRegionOffset(32, call, 0), static_cast<uint32_t>(32 * 10));  // 320
	EXPECT_EQ(GetVertexBufferRegionOffset(32, call, 64), static_cast<uint32_t>(64 + 320)); // 384
	EXPECT_EQ(GetIndexBufferRegionOffset(false, call, 0), static_cast<uint32_t>(2 * 20)); // 40
	EXPECT_EQ(GetIndexBufferRegionOffset(true, call, 0), static_cast<uint32_t>(4 * 20));  // 80

	// Sizes with explicit VertexCount:
	EXPECT_EQ(GetVertexBufferRegionSize(32, call), static_cast<uint32_t>(32 * 100)); // 3200
	EXPECT_EQ(GetIndexBufferRegionSize(false, call), static_cast<uint32_t>(2 * 150)); // 300
	EXPECT_EQ(GetIndexBufferRegionSize(true, call), static_cast<uint32_t>(4 * 150));  // 600

	// VertexCount estimate when zero: (3*150+10)/20+3 = 460/20+3 = 26:
	constexpr DrawCallRange no_verts{ .VertexCount = 0, .IndexCount = 150, .FirstVertex = 0, .FirstIndex = 0 };
	EXPECT_EQ(GetVertexBufferRegionSize(32, no_verts), static_cast<uint32_t>(32 * 26)); // 832

	// A null call_info becomes a default DrawCallRange, so the math must stay finite and start at the bind offset:
	constexpr DrawCallRange none{};
	EXPECT_EQ(GetVertexBufferRegionOffset(32, none, 64), 64u);
	EXPECT_EQ(GetIndexBufferRegionOffset(true, none, 8), 8u);
	EXPECT_EQ(GetIndexBufferRegionSize(true, none), 0u);

	return 0;
}
