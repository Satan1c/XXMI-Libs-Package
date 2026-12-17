#include "../../Core/UavCounter.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	// Zero is a real count, and -1 is the keep sentinel written out:
	{
		uint32_t counter = 7;
		EXPECT_TRUE(ParseUavCounter(0, &counter));
		EXPECT_EQ(counter, 0u);

		EXPECT_TRUE(ParseUavCounter(-1, &counter));
		EXPECT_EQ(counter, UAV_COUNT_KEEP);

		EXPECT_TRUE(ParseUavCounter(12, &counter));
		EXPECT_EQ(counter, 12u);
	}

	// Any other negative number is rejected and leaves the count as it was:
	{
		uint32_t counter = 7;
		EXPECT_FALSE(ParseUavCounter(-2, &counter));
		EXPECT_EQ(counter, 7u);
	}

	return 0;
}
