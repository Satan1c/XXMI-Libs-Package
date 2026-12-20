// Product of two ini integers: a result that does not fit an int is rejected instead of overflowing.
#include "Core/Values.h"
#include "tests/test_support.h"

#include <limits>

using namespace xxmi;

int main()
{
	int result = 0;

	EXPECT_TRUE(checked_int_product(16, 1000, &result));
	EXPECT_EQ(result, 16000);

	// The largest product that still fits:
	EXPECT_TRUE(checked_int_product(std::numeric_limits<int>::max(), 1, &result));
	EXPECT_EQ(result, std::numeric_limits<int>::max());

	// 65536 * 32768 is 2^31, one more than INT_MAX:
	EXPECT_FALSE(checked_int_product(65536, 32768, &result));
	EXPECT_FALSE(checked_int_product(std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), &result));

	// A failed product leaves the output alone:
	result = 7;
	EXPECT_FALSE(checked_int_product(100000, 100000, &result));
	EXPECT_EQ(result, 7);

	// Negative factors keep their sign and are range checked too:
	EXPECT_TRUE(checked_int_product(-4, 8, &result));
	EXPECT_EQ(result, -32);
	EXPECT_FALSE(checked_int_product(std::numeric_limits<int>::min(), 2, &result));

	return 0;
}
