// The element count of a UAV into a buffer that override_num_elements resized.
#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	// The view grows to the end of the resized buffer:
	EXPECT_EQ(resized_view_elements(100, 0, 40), 100u);
	EXPECT_EQ(resized_view_elements(100, 30, 40), 70u);

	// It never shrinks:
	EXPECT_EQ(resized_view_elements(50, 30, 40), 40u);

	// Without an override it stays as it is:
	EXPECT_EQ(resized_view_elements(-1, 0, 40), 40u);
	EXPECT_EQ(resized_view_elements(-1, 30, 40), 40u);

	// A first element at or past the resized end must not wrap to a huge count:
	EXPECT_EQ(resized_view_elements(30, 30, 40), 40u);
	EXPECT_EQ(resized_view_elements(10, 30, 40), 40u);

	return 0;
}
