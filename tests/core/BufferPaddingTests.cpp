// pad_buffer_data copies, never aliases, and zero-fills up to the requested size.
#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

#include <vector>

using namespace xxmi;

int main()
{
	const unsigned char source[3] = { 1, 2, 3 };

	const std::vector<unsigned char> grown = pad_buffer_data(source, 3, 6);
	EXPECT_EQ(grown.size(), static_cast<size_t>(6));
	EXPECT_EQ(grown[2], static_cast<unsigned char>(3));
	EXPECT_EQ(grown[3], static_cast<unsigned char>(0));
	EXPECT_EQ(grown[5], static_cast<unsigned char>(0));

	// No data at all is a buffer of zeroes:
	const std::vector<unsigned char> zeroes = pad_buffer_data(nullptr, 0, 4);
	EXPECT_EQ(zeroes.size(), static_cast<size_t>(4));
	EXPECT_EQ(zeroes[3], static_cast<unsigned char>(0));

	// A smaller size than the data is not this helper's case; it keeps the data it was given:
	EXPECT_EQ(pad_buffer_data(source, 3, 2).size(), static_cast<size_t>(3));

	return 0;
}
