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

	// The size of a region copy counts from the offset, also when the offset is above the size:
	EXPECT_TRUE(clamp_region_copy(8192, 8192, 0, 256, 1024, &range));
	EXPECT_EQ(range.offset, static_cast<size_t>(256));
	EXPECT_EQ(range.size, static_cast<size_t>(1024));

	EXPECT_TRUE(clamp_region_copy(8192, 8192, 0, 4096, 256, &range));
	EXPECT_EQ(range.offset, static_cast<size_t>(4096));
	EXPECT_EQ(range.size, static_cast<size_t>(256));

	// It is cut to what is left of the source and to the destination:
	EXPECT_TRUE(clamp_region_copy(4352, 8192, 0, 4096, 1024, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(256));

	EXPECT_TRUE(clamp_region_copy(8192, 128, 0, 4096, 256, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(128));

	// Only a structured buffer needs whole elements, so any other size stays as it is:
	EXPECT_TRUE(clamp_region_copy(8192, 8192, 48, 0, 256, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(240));

	EXPECT_TRUE(clamp_region_copy(8192, 8192, 0, 0, 250, &range));
	EXPECT_EQ(range.size, static_cast<size_t>(250));

	EXPECT_TRUE(!clamp_region_copy(256, 256, 0, 4096, 256, &range));
	EXPECT_TRUE(!clamp_region_copy(256, 256, 0, 256, 256, &range));
	EXPECT_TRUE(!clamp_region_copy(256, 256, 64, 0, 48, &range));

	// A readback copies a constant buffer whole and a structured buffer by whole elements:
	range = widen_readback_range({ 20, 8 }, 256, 0, false);
	EXPECT_EQ(range.offset, static_cast<size_t>(20));
	EXPECT_EQ(range.size, static_cast<size_t>(8));

	range = widen_readback_range({ 20, 8 }, 256, 0, true);
	EXPECT_EQ(range.offset, static_cast<size_t>(0));
	EXPECT_EQ(range.size, static_cast<size_t>(256));

	range = widen_readback_range({ 20, 8 }, 256, 16, false);
	EXPECT_EQ(range.offset, static_cast<size_t>(16));
	EXPECT_EQ(range.size, static_cast<size_t>(16));

	range = widen_readback_range({ 12, 8 }, 256, 16, false);
	EXPECT_EQ(range.offset, static_cast<size_t>(0));
	EXPECT_EQ(range.size, static_cast<size_t>(32));

	range = widen_readback_range({ 250, 6 }, 256, 24, false);
	EXPECT_EQ(range.offset, static_cast<size_t>(240));
	EXPECT_EQ(range.size, static_cast<size_t>(16));

	return 0;
}
