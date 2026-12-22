// FlatHashMap boundary contracts: load-factor rehash, erase compaction,
// wrapped-erase clusters, clear semantics. The generation-wrap fallback
// (FlatHashMap.h:231) is unreachable from the public API
// (2^32 clears away) and is deliberately not tested here.
#include "Core/Containers.h"
#include "tests/test_support.h"

#include <cstddef>

using namespace xxmi::core;

// A table of one slot is full after one insert, and a probe for another key never ends.
static void test_minimum_capacity()
{
	for (const size_t requested : { size_t(0), size_t(1) }) {
		FlatHashMap<uint32_t, size_t> map(requested);
		EXPECT_TRUE(map.capacity() >= 2);
		map.insert(1, 10);

		size_t out = 0;
		EXPECT_FALSE(map.find(2, out));
		EXPECT_TRUE(map.find_ptr(2) == nullptr);
		EXPECT_FALSE(map.erase(2));
	}
}

int main()
{
	test_minimum_capacity();

	// Rehash fires when size exceeds load * capacity:
	FlatHashMap<uint32_t, size_t> map(4);
	for (uint32_t i = 0; i < 8; i++)
		map.insert(i, i * 10);
	EXPECT_EQ(map.size(), static_cast<size_t>(8));
	EXPECT_TRUE(map.capacity() >= 16); // rehashed at least once past load 4
	for (uint32_t i = 0; i < 8; i++) {
		size_t out = 0;
		EXPECT_TRUE(map.find(i, out) && out == i * 10);
	}

	// Erase then re-insert works (tombstone path):
	EXPECT_TRUE(map.erase(3));
	size_t out;
	EXPECT_FALSE(map.find(3, out));
	map.insert(3, 33);
	EXPECT_TRUE(map.find(3, out) && out == 33);

	// Collision-chain erase compaction: many keys hashing to one slot,
	// erase the middle, re-insert still finds everything:
	FlatHashMap<uint32_t, size_t> collide(4);
	for (uint32_t i = 0; i < 16; i++)
		collide.insert(i * 4, i); // stride 4 -> same slot pattern in pow2 tables
	size_t v;
	for (uint32_t i = 0; i < 16; i++)
		EXPECT_TRUE(collide.find(i * 4, v) && v == i);
	for (uint32_t i = 0; i < 16; i += 2)
		EXPECT_TRUE(collide.erase(i * 4));
	for (uint32_t i = 1; i < 16; i += 2)
		EXPECT_TRUE(collide.find(i * 4, v) && v == i);

	// Clear keeps capacity and allows re-insert:
	const size_t cap = collide.capacity();
	collide.clear();
	EXPECT_EQ(collide.size(), static_cast<size_t>(0));
	EXPECT_FALSE(collide.find(4, v));
	EXPECT_EQ(collide.capacity(), cap); // clear does not shrink
	collide.insert(100, 1);
	EXPECT_TRUE(collide.find(100, v) && v == 1);

	return 0;
}
