// The offsets of a shader blob come from the game, so a section may point anywhere.
// Each blob is a heap block of its exact size, for ASan to report a read past it.
#include "Core/ShaderText.h"
#include "tests/test_support.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

using namespace xxmi;

namespace {

constexpr size_t BLOB_SIZE = 36;
constexpr size_t SECTION_OFFSET = 16;
constexpr size_t LARGEST_DATA = BLOB_SIZE - SECTION_OFFSET - DXBC_SECTION_HEADER_SIZE;

bool fits_with_data_size(const uint32_t data_size)
{
	std::vector<uint8_t> blob(BLOB_SIZE);
	std::memcpy(blob.data() + SECTION_OFFSET + DXBC_SIGNATURE_SIZE, &data_size, sizeof(data_size));

	return dxbc_section_fits(blob.data(), blob.size(), SECTION_OFFSET);
}

bool fits_at(const size_t offset)
{
	const std::vector<uint8_t> blob(BLOB_SIZE);

	return dxbc_section_fits(blob.data(), blob.size(), offset);
}

}

int main()
{
	EXPECT_TRUE(fits_with_data_size(0));
	EXPECT_TRUE(fits_with_data_size(LARGEST_DATA));
	EXPECT_FALSE(fits_with_data_size(LARGEST_DATA + 1));
	EXPECT_FALSE(fits_with_data_size(UINT32_MAX));

	// The last header that fits, then headers that start inside, at and far past the end:
	EXPECT_TRUE(fits_at(BLOB_SIZE - DXBC_SECTION_HEADER_SIZE));
	EXPECT_FALSE(fits_at(BLOB_SIZE - DXBC_SIGNATURE_SIZE));
	EXPECT_FALSE(fits_at(BLOB_SIZE));
	EXPECT_FALSE(fits_at(0x7fffff00));
	EXPECT_FALSE(fits_at(SIZE_MAX));

	return 0;
}
