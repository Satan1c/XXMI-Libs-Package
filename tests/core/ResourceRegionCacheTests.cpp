#include "Core/ResourceRegions.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi::core;

namespace {
struct TestKey {
	uint64_t ptr;
	uint32_t offset;
	uint32_t size;
	bool operator==(const TestKey &) const = default;
};
struct TestKeyHasher {
	size_t operator()(const TestKey &k) const { return k.ptr * 31 ^ (static_cast<uint64_t>(k.offset) << 16) ^ k.size; }
};
using Cache = ResourceRegionCache<TestKey, TestKeyHasher>;
using SpatialCache = ResourceRegionCache<SpatialHashKey, SpatialHashKeyHasher>;
}

int main()
{
	// No write: the entry is a hit.
	{
		Cache cache(16);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 0xAAAA);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }) != nullptr);
		EXPECT_EQ(*cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }), static_cast<uint32_t>(0xAAAA));
	}

	// A write over the region is a miss; other resources and disjoint regions survive:
	{
		Cache cache(16);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 1);
		cache.insert({ .ptr = 1, .offset = 64, .size = 64 }, 2);
		cache.insert({ .ptr = 2, .offset = 0, .size = 64 }, 3);

		cache.invalidate(1, 32, 16);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }) == nullptr);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 64, .size = 64 }) != nullptr);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 2, .offset = 0, .size = 64 }) != nullptr);

		// Adjacent bytes do not overlap (half-open interval):
		cache.invalidate(1, 128, 16);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 64, .size = 64 }) != nullptr);
	}

	// ALL_REGIONS drops the whole resource, and it can be cached again afterwards:
	{
		Cache cache(16);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 1);
		cache.insert({ .ptr = 1, .offset = 64, .size = 64 }, 2);
		cache.insert({ .ptr = 2, .offset = 0, .size = 64 }, 3);

		cache.invalidate(1, 0, Cache::ALL_REGIONS);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }) == nullptr);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 64, .size = 64 }) == nullptr);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 2, .offset = 0, .size = 64 }) != nullptr);

		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 9);
		EXPECT_EQ(*cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }), static_cast<uint32_t>(9));
	}

	// Re-inserting a key updates it, and clear() empties everything:
	{
		Cache cache(16);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 1);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 2);
		EXPECT_EQ(*cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }), static_cast<uint32_t>(2));

		cache.clear();
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }) == nullptr);
	}

	// clear() also drops the per-resource index, so a stale key cannot erase a re-inserted entry:
	{
		Cache cache(16);
		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 1);
		cache.clear();

		cache.insert({ .ptr = 1, .offset = 0, .size = 64 }, 2);
		cache.invalidate(1, 128, 16);
		EXPECT_EQ(*cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }), static_cast<uint32_t>(2));

		cache.invalidate(1, 0, Cache::ALL_REGIONS);
		EXPECT_TRUE(cache.find_ptr({ .ptr = 1, .offset = 0, .size = 64 }) == nullptr);
	}

	// The region of a spatial hash covers its three floats, in whatever order they come:
	{
		const SpatialHashKey key = make_spatial_hash_key(1, 7, 4, 5, 0.125f);
		EXPECT_EQ(key.offset, static_cast<uint32_t>(16));
		EXPECT_EQ(key.size, static_cast<uint32_t>(16));
	}

	// Spatial hashes over the same bytes differ by the order of the floats and by the cell size:
	{
		SpatialCache cache(16);
		cache.insert(make_spatial_hash_key(1, 4, 5, 7, 0.125f), 1);
		cache.insert(make_spatial_hash_key(1, 4, 6, 7, 0.125f), 2);
		cache.insert(make_spatial_hash_key(1, 4, 5, 7, 0.25f), 3);

		EXPECT_EQ(*cache.find_ptr(make_spatial_hash_key(1, 4, 5, 7, 0.125f)), static_cast<uint32_t>(1));
		EXPECT_EQ(*cache.find_ptr(make_spatial_hash_key(1, 4, 6, 7, 0.125f)), static_cast<uint32_t>(2));
		EXPECT_EQ(*cache.find_ptr(make_spatial_hash_key(1, 4, 5, 7, 0.25f)), static_cast<uint32_t>(3));
		EXPECT_TRUE(cache.find_ptr(make_spatial_hash_key(1, 7, 5, 4, 0.125f)) == nullptr);
	}

	// A write to the last float drops the hash, and a write just past it does not:
	{
		SpatialCache cache(16);
		const SpatialHashKey key = make_spatial_hash_key(1, 4, 5, 7, 0.125f);
		cache.insert(key, 1);

		cache.invalidate(1, 32, 16);
		EXPECT_TRUE(cache.find_ptr(key) != nullptr);

		cache.invalidate(1, 28, 4);
		EXPECT_TRUE(cache.find_ptr(key) == nullptr);
	}

	return 0;
}
