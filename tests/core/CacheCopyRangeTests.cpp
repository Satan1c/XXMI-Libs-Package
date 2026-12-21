// The source range of a cached buffer copy: an empty box copies nothing, no box copies the whole source.
#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi;

int main()
{
	CacheCopyRange range;

	EXPECT_EQ(resolve_cache_copy_range(false, 0, 0, 100, &range), CacheCopyResult::COPY);
	EXPECT_EQ(range.offset, static_cast<size_t>(0));
	EXPECT_EQ(range.size, static_cast<size_t>(100));

	EXPECT_EQ(resolve_cache_copy_range(true, 10, 30, 100, &range), CacheCopyResult::COPY);
	EXPECT_EQ(range.offset, static_cast<size_t>(10));
	EXPECT_EQ(range.size, static_cast<size_t>(20));

	// Empty and inverted boxes copy nothing; they used to read as "whole source from the offset".
	EXPECT_EQ(resolve_cache_copy_range(true, 50, 50, 100, &range), CacheCopyResult::NOTHING);
	EXPECT_EQ(resolve_cache_copy_range(true, 50, 40, 100, &range), CacheCopyResult::NOTHING);

	// The box ends past the cached data, including sums that wrap 32 bits:
	EXPECT_EQ(resolve_cache_copy_range(true, 90, 110, 100, &range), CacheCopyResult::UNCACHED);
	EXPECT_EQ(resolve_cache_copy_range(true, 4294967290u, 4294967295u, 100, &range), CacheCopyResult::UNCACHED);

	EXPECT_EQ(resolve_cache_copy_range(false, 0, 0, 0, &range), CacheCopyResult::UNCACHED);

	// Only a copy of the whole buffer may start a snapshot:
	EXPECT_TRUE(copy_covers_buffer(0, 64, 64));
	EXPECT_TRUE(!copy_covers_buffer(16, 48, 64));
	EXPECT_TRUE(!copy_covers_buffer(0, 16, 64));

	// A view of a snapshot is cut to the snapshot, and a size of 0 takes what is left after the offset:
	EXPECT_TRUE(clamp_cache_view(100, 10, 20, &range));
	EXPECT_EQ(range.offset, static_cast<size_t>(10));
	EXPECT_EQ(range.size, static_cast<size_t>(20));

	EXPECT_TRUE(clamp_cache_view(100, 10, 0, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(90));

	EXPECT_TRUE(clamp_cache_view(100, 10, 4000000000u, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(90));

	EXPECT_TRUE(clamp_cache_view(100, 99, 5, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(1));

	EXPECT_TRUE(!clamp_cache_view(100, 100, 5, &range));
	EXPECT_TRUE(!clamp_cache_view(100, SIZE_MAX, 1, &range));
	EXPECT_TRUE(!clamp_cache_view(0, 0, 0, &range));

	return 0;
}
