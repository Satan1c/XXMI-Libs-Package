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

	return 0;
}
