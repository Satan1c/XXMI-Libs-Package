// How much of a Store range is inside the source buffer; the rest of the range becomes 0.
#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi;

static void TestInsideTheBuffer()
{
	EXPECT_EQ(readable_value_count(256, 20, 16), static_cast<size_t>(16));
	EXPECT_EQ(readable_value_count(256, 192, 16), static_cast<size_t>(16));
	EXPECT_EQ(readable_value_count(64, 0, 16), static_cast<size_t>(16));
}

static void TestPartlyPastTheEnd()
{
	EXPECT_EQ(readable_value_count(256, 196, 16), static_cast<size_t>(15));
	EXPECT_EQ(readable_value_count(256, 252, 16), static_cast<size_t>(1));

	// A value that is only half inside does not count:
	EXPECT_EQ(readable_value_count(258, 252, 16), static_cast<size_t>(1));
	EXPECT_EQ(readable_value_count(258, 256, 16), static_cast<size_t>(0));
}

static void TestFullyPastTheEnd()
{
	EXPECT_EQ(readable_value_count(256, 256, 16), static_cast<size_t>(0));
	EXPECT_EQ(readable_value_count(0, 0, 16), static_cast<size_t>(0));

	// Index 2^30 is byte 2^32, which would wrap to 0 in 32 bits:
	EXPECT_EQ(readable_value_count(256, uint64_t{1} << 32, 16), static_cast<size_t>(0));
	EXPECT_EQ(readable_value_count(256, uint64_t{UINT32_MAX} * 4, 16), static_cast<size_t>(0));
}

static void TestOneValue()
{
	EXPECT_EQ(readable_value_count(256, 0, 1), static_cast<size_t>(1));
	EXPECT_EQ(readable_value_count(256, 252, 1), static_cast<size_t>(1));
	EXPECT_EQ(readable_value_count(256, 256, 1), static_cast<size_t>(0));
	EXPECT_EQ(readable_value_count(2, 0, 1), static_cast<size_t>(0));
}

// Reading a range must give what one read per value gives.
static void TestMatchesSingleReads()
{
	for (const size_t byte_width : {0, 3, 4, 16, 30, 64}) {
		for (uint64_t offset = 0; offset < 80; offset += 4) {
			size_t singles = 0;
			for (uint64_t i = 0; i < 6; i++)
				singles += readable_value_count(byte_width, offset + i * 4, 1);

			EXPECT_EQ(readable_value_count(byte_width, offset, 6), singles);
		}
	}
}

int main()
{
	TestInsideTheBuffer();
	TestPartlyPastTheEnd();
	TestFullyPastTheEnd();
	TestOneValue();
	TestMatchesSingleReads();

	return 0;
}
