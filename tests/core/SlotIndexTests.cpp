// slot_from_float rejects every value that would index past a slot table.
#include "Core/Values.h"
#include "tests/test_support.h"

#include <cmath>
#include <limits>

using namespace xxmi;

int main()
{
	size_t slot = 99;

	EXPECT_EQ(slot_from_float(0.0f, 14, &slot), true);
	EXPECT_EQ(slot, static_cast<size_t>(0));

	EXPECT_EQ(slot_from_float(13.9f, 14, &slot), true);
	EXPECT_EQ(slot, static_cast<size_t>(13));

	EXPECT_EQ(slot_from_float(14.0f, 14, &slot), false);
	EXPECT_EQ(slot_from_float(1000000.0f, 14, &slot), false);
	EXPECT_EQ(slot_from_float(-1.0f, 14, &slot), false);
	EXPECT_EQ(slot_from_float(std::numeric_limits<float>::quiet_NaN(), 14, &slot), false);
	EXPECT_EQ(slot_from_float(std::numeric_limits<float>::infinity(), 14, &slot), false);
	EXPECT_EQ(slot_from_float(-std::numeric_limits<float>::infinity(), 14, &slot), false);
	EXPECT_EQ(slot_from_float(4294967296.0f, 14, &slot), false);

	// Saturating conversions:
	constexpr float nan = std::numeric_limits<float>::quiet_NaN();
	constexpr float inf = std::numeric_limits<float>::infinity();
	EXPECT_EQ(uint_from_float(12.7f), 12u);
	EXPECT_EQ(uint_from_float(-5.0f), 0u);
	EXPECT_EQ(uint_from_float(nan), 0u);
	EXPECT_EQ(uint_from_float(inf), std::numeric_limits<uint32_t>::max());
	EXPECT_EQ(uint_from_float(1e20f), std::numeric_limits<uint32_t>::max());
	EXPECT_EQ(int_from_float(-5.9f), -5);
	EXPECT_EQ(int_from_float(nan), 0);
	EXPECT_EQ(int_from_float(-inf), std::numeric_limits<int32_t>::min());
	EXPECT_EQ(int_from_float(1e20f), std::numeric_limits<int32_t>::max());

	return 0;
}
