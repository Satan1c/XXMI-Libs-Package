// tests/core/PageVersionedCacheTests.cpp
#include "Core/Containers.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi;

namespace {
struct TestKey {
	uint32_t offset;
	uint32_t size;
	bool operator==(const TestKey &) const = default;
};
struct TestKeyHasher {
	size_t operator()(const TestKey &k) const { return (static_cast<uint64_t>(k.offset) << 32) | k.size; }
};
}

int main()
{
	// Sub-64KB buffers (1-255 pages) previously sized the cache to 0/1,
	// making find_ptr() loop forever on a miss.
	// The capacity floor of 2 keeps one probe slot free;
	// regression for the previously-hanging range:
	{
		PageVersionedCache<TestKey, TestKeyHasher> small_cache;
		small_cache.Initialize(32768); // 128 pages -> raw capacity 1, floored to 2
		small_cache.Add({ .offset = 0, .size = 64 }, 0xDDDD);
		EXPECT_EQ(small_cache.Get({ .offset = 0, .size = 64 }), static_cast<uint32_t>(0xDDDD));
		EXPECT_EQ(small_cache.Get({ .offset = 64, .size = 64 }), static_cast<uint32_t>(0)); // miss must terminate
		small_cache.Add({ .offset = 1000, .size = 64 }, 0xEEEE);
		EXPECT_EQ(small_cache.Get({ .offset = 1000, .size = 64 }), static_cast<uint32_t>(0xEEEE));
	}

	PageVersionedCache<TestKey, TestKeyHasher> cache;
	cache.Initialize(65536); // 256 pages -> cache capacity 2

	// Add + Get round-trip:
	cache.Add({ .offset = 0, .size = 64 }, 0xAAAA);
	EXPECT_EQ(cache.Get({ .offset = 0, .size = 64 }), static_cast<uint32_t>(0xAAAA));
	EXPECT_EQ(cache.Get({ .offset = 64, .size = 64 }), static_cast<uint32_t>(0)); // different key

	// Out-of-range page is ignored:
	cache.Add({ .offset = 100000, .size = 64 }, 0xBBBB);
	EXPECT_EQ(cache.Get({ .offset = 100000, .size = 64 }), static_cast<uint32_t>(0));

	// Invalidate a page bumps its version -> that page's entries go stale:
	cache.Invalidate(0, 256);
	EXPECT_EQ(cache.Get({ .offset = 0, .size = 64 }), static_cast<uint32_t>(0)); // page 0 invalidated

	// Entries in OTHER pages survive:
	cache.Add({ .offset = 300, .size = 64 }, 0xCCCC); // page 1
	cache.Invalidate(0, 256);       // page 0 only
	EXPECT_EQ(cache.Get({ .offset = 300, .size = 64 }), static_cast<uint32_t>(0xCCCC)); // page 1 untouched

	// Clear resets everything:
	cache.Clear();
	EXPECT_EQ(cache.GetSize(), static_cast<size_t>(0));
	EXPECT_EQ(cache.Get({ .offset = 300, .size = 64 }), static_cast<uint32_t>(0));

	// Re-Initialize with the same size clears; with a new size re-pages:
	cache.Initialize(65536);
	cache.Add({ .offset = 0, .size = 64 }, 0x1111);
	cache.Initialize(131072); // new size -> re-page, cache cleared
	EXPECT_EQ(cache.GetSize(), static_cast<size_t>(0));
	cache.Add({ .offset = 1500, .size = 64 }, 0x2222); // page 5 now exists
	EXPECT_EQ(cache.Get({ .offset = 1500, .size = 64 }), static_cast<uint32_t>(0x2222));

	// A write to a later page of a multi-page region invalidates its hash:
	{
		PageVersionedCache<TestKey, TestKeyHasher> spanning;
		spanning.Initialize(4096);
		const TestKey region{ .offset = 0, .size = 1000 }; // pages 0-3
		spanning.Add(region, 0xAAAA);
		EXPECT_EQ(spanning.Get(region), static_cast<uint32_t>(0xAAAA));

		spanning.Invalidate(512, 600); // page 2 only
		EXPECT_EQ(spanning.Get(region), static_cast<uint32_t>(0));

		// A write outside the region leaves it valid:
		spanning.Add(region, 0xBBBB);
		spanning.Invalidate(2048, 2100);
		EXPECT_EQ(spanning.Get(region), static_cast<uint32_t>(0xBBBB));
	}

	return 0;
}
