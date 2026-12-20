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

	return 0;
}
