// PoolIndex boundary surface not covered by PoolIndexTests.cpp:
// pool-size contracts before/around Initialize,
// frame-based expiration with the reset callback, GetLastUpdateFrame tracking,
// ResetSlotMetadata,
// and SPATIAL nearby-cell reuse with frame-scale radius scaling.
// The UINT32_MAX hash collides with the empty-slot sentinel
// (indistinguishable state) - only reachable behavior is pinned here,
// never the sentinel itself.
#include "Core/PoolIndex.h"
#include "tests/test_support.h"

#include <bit>
#include <cstddef>
#include <limits>
#include <vector>

using namespace xxmi::core;

int main()
{
	// A key equal to the empty-slot sentinel is still evicted with its slot, so a later read misses:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = false;
		pool.Initialize(2);
		const PoolIndexEnv env;
		const float sentinel_id = std::bit_cast<float>(UINT32_MAX);

		EXPECT_EQ(pool.GetElementIndex(sentinel_id, false, true, env), static_cast<size_t>(0));
		EXPECT_EQ(pool.GetElementIndex(1.0f, false, true, env), static_cast<size_t>(1));
		EXPECT_EQ(pool.GetElementIndex(2.0f, false, true, env), static_cast<size_t>(0));
		EXPECT_EQ(pool.GetElementIndex(sentinel_id, false, false, env), SIZE_MAX);
	}

	// Ids that are not representable as integers still land inside the ring:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::RING;
		pool.Initialize(3);
		EXPECT_EQ(pool.RingIndex(std::numeric_limits<float>::quiet_NaN()), static_cast<size_t>(0));
		EXPECT_TRUE(pool.RingIndex(std::numeric_limits<float>::infinity()) < 3);
		EXPECT_TRUE(pool.RingIndex(-std::numeric_limits<float>::infinity()) < 3);
		EXPECT_TRUE(pool.RingIndex(3.0e30f) < 3);
		EXPECT_EQ(pool.RingIndex(-2.0f), static_cast<size_t>(1));
	}

	// A pool_size from an ini file is capped before any element is allocated:
	{
		EXPECT_EQ(limit_pool_size(1), static_cast<size_t>(1));
		EXPECT_EQ(limit_pool_size(static_cast<int>(MAX_POOL_SIZE)), MAX_POOL_SIZE);
		EXPECT_EQ(limit_pool_size(static_cast<int>(MAX_POOL_SIZE) + 1), MAX_POOL_SIZE);
		EXPECT_EQ(limit_pool_size(std::numeric_limits<int>::max()), MAX_POOL_SIZE);
	}

	// Pool size before initialization, and Initialize(0) as a no-op:
	{
		PoolIndex pool;
		EXPECT_EQ(pool.GetPoolSize(), SIZE_MAX); // never initialized
		pool.Initialize(0); // no-op: pool_size 0 returns early
		EXPECT_EQ(pool.GetPoolSize(), SIZE_MAX);
		pool.Initialize(3);
		EXPECT_EQ(pool.GetPoolSize(), static_cast<size_t>(3));
	}

	// Expiration: FIFO pool with a 2-frame timeout.
	// Key 11 is assigned at frame 0;
	// at frame 3 the expiration scan evicts it and fires the reset callback;
	// a subsequent read of key 11 misses:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.expiration_timeout_frames = 2;
		pool.reset_expired_elements = true;
		int resets = 0;
		pool.reset_element = [&](size_t) { resets++; };
		pool.Initialize(2);

		PoolIndexEnv env; // frame_no = 0
		const size_t s0 = pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		EXPECT_TRUE(s0 != SIZE_MAX);

		env.frame_no = 3; // 3 - 0 > 2: key 11 expires on the next call
		const size_t s1 = pool.GetElementIndex(BitCastToFloat(22), false, true, env);
		EXPECT_TRUE(resets >= 1);
		EXPECT_TRUE(s1 != SIZE_MAX);

		// Key 11 is gone: a read (no allocation) misses:
		pool.allocate_slot_on_missing = false;
		EXPECT_EQ(pool.GetElementIndex(BitCastToFloat(11), false, false, env), SIZE_MAX);
	}

	// GetLastUpdateFrame tracks the assigning frame; reads do NOT refresh it
	// (read_refreshes_expiration defaults to false):
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(2);

		PoolIndexEnv env;
		env.frame_no = 5;
		const size_t s = pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		EXPECT_TRUE(s != SIZE_MAX);
		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(11), false, env), 5u);

		env.frame_no = 7;
		pool.GetElementIndex(BitCastToFloat(11), false, false, env); // read
		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(11), false, env), 5u); // unchanged
	}

	// GetLastUpdateFrame reads the element its index picks, not the first one.
	// An index out of range wraps, as for any other access:
	{
		PoolIndex pool;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(3);

		PoolIndexEnv env;
		env.frame_no = 5;
		pool.GetElementIndex(0.0f, false, true, env);
		env.frame_no = 7;
		pool.GetElementIndex(1.0f, false, true, env);

		EXPECT_EQ(pool.GetLastUpdateFrame(0.0f, false, env), 5u);
		EXPECT_EQ(pool.GetLastUpdateFrame(1.0f, false, env), 7u);
		EXPECT_EQ(pool.GetLastUpdateFrame(4.0f, false, env), 7u);
		EXPECT_EQ(pool.GetLastUpdateFrame(-1.0f, false, env), NO_UPDATE_FRAME); // never written

		env.frame_no = 16; // 16 - 5 > 10: only element 0 expires
		EXPECT_EQ(pool.GetLastUpdateFrame(0.0f, false, env), NO_UPDATE_FRAME);
		EXPECT_EQ(pool.GetLastUpdateFrame(1.0f, false, env), 7u);
	}

	// GetLastUpdateFrame of a keyed pool: by key or by the element the key owns,
	// and no frame for a key that owns none:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(2);

		PoolIndexEnv env;
		env.frame_no = 5;
		pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		env.frame_no = 7;
		const size_t element = pool.GetElementIndex(BitCastToFloat(22), false, true, env);

		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(22), false, env), 7u);
		EXPECT_EQ(pool.GetLastUpdateFrame(static_cast<float>(element), true, env), 7u);
		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(33), false, env), NO_UPDATE_FRAME);
	}

	// Without expiration no frame is recorded, and a reset does not make one up:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.Initialize(2);

		PoolIndexEnv env;
		env.frame_no = 5;
		pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(11), false, env), NO_UPDATE_FRAME);

		pool.ResetSlotMetadata();
		pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		EXPECT_EQ(pool.GetLastUpdateFrame(BitCastToFloat(11), false, env), NO_UPDATE_FRAME);
	}

	// A reset forgets every frame at once, even in a frame that the timeout still covers.
	// The next expiration check resets every element that was not written since:
	{
		PoolIndex pool;
		pool.expiration_timeout_frames = 10;
		pool.reset_expired_elements = true;
		int resets = 0;
		pool.reset_element = [&](size_t) { resets++; };
		pool.Initialize(3);

		PoolIndexEnv env;
		env.frame_no = 5;
		pool.GetElementIndex(0.0f, false, true, env);
		pool.ResetSlotMetadata();
		EXPECT_EQ(pool.GetLastUpdateFrame(0.0f, false, env), NO_UPDATE_FRAME);
		EXPECT_EQ(pool.GetLastUpdateFrame(1.0f, false, env), NO_UPDATE_FRAME);

		pool.GetElementIndex(1.0f, false, true, env);
		EXPECT_EQ(pool.GetLastUpdateFrame(1.0f, false, env), 5u);
		EXPECT_EQ(resets, 0);

		env.frame_no = 6;
		EXPECT_EQ(pool.GetLastUpdateFrame(0.0f, false, env), NO_UPDATE_FRAME);
		EXPECT_EQ(pool.GetLastUpdateFrame(1.0f, false, env), 5u);
		EXPECT_EQ(resets, 2);
	}

	// ResetSlotMetadata clears the map and slot metadata:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.Initialize(2);

		const PoolIndexEnv env;
		const size_t s0 = pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		EXPECT_TRUE(s0 != SIZE_MAX);

		pool.ResetSlotMetadata();
		pool.allocate_slot_on_missing = false;
		EXPECT_EQ(pool.GetElementIndex(BitCastToFloat(11), false, false, env), SIZE_MAX);
	}

	// SPATIAL: exact-cell hit, nearby-cell reuse within the radius,
	// and a beyond-radius cell getting its own slot.
	// frame_scale scales the radius relative to the 120 FPS reference
	// (effective = ceil(radius * scale)):
	{
		const uint32_t cell000 = PackCellCoords(0.0f, 0.0f, 0.0f, 1.0f);
		const uint32_t cell100 = PackCellCoords(1.0f, 0.0f, 0.0f, 1.0f);
		const uint32_t cell300 = PackCellCoords(3.0f, 0.0f, 0.0f, 1.0f);

		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.allocate_slot_on_missing = true;
		pool.spatial_radius = 1;
		pool.Initialize(4);

		PoolIndexEnv env;
		env.frame_scale = 1.0f; // effective radius 1

		const size_t s0 = pool.GetElementIndex(BitCastToFloat(cell000), false, true, env);
		EXPECT_TRUE(s0 != SIZE_MAX);

		// Distance 1 <= radius: reuse the slot:
		const size_t s1 = pool.GetElementIndex(BitCastToFloat(cell100), false, true, env);
		EXPECT_EQ(s1, s0);

		// Distance 2 from the (re-keyed) cell (1,0,0) > radius: new slot:
		const size_t s3 = pool.GetElementIndex(BitCastToFloat(cell300), false, true, env);
		EXPECT_TRUE(s3 != s0);
	}

	// frame_scale 2.0 doubles the effective radius to 2:
	// a distance-2 cell now reuses instead of allocating:
	{
		const uint32_t cell000 = PackCellCoords(0.0f, 0.0f, 0.0f, 1.0f);
		const uint32_t cell020 = PackCellCoords(0.0f, 2.0f, 0.0f, 1.0f);

		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.allocate_slot_on_missing = true;
		pool.spatial_radius = 1;
		pool.Initialize(4);

		PoolIndexEnv env;
		env.frame_scale = 2.0f; // effective radius 2

		const size_t a = pool.GetElementIndex(BitCastToFloat(cell000), false, true, env);
		const size_t b = pool.GetElementIndex(BitCastToFloat(cell020), false, true, env);
		EXPECT_EQ(b, a); // distance 2 <= radius 2: reuse
	}

	// Crossing x = 0 reuses the slot too, although the cells left of it have remapped ids:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.spatial_radius = 1;
		pool.Initialize(4);

		PoolIndexEnv env;
		env.frame_scale = 1.0f; // effective radius 1

		const size_t right = pool.GetElementIndex(BitCastToFloat(PackCellCoords(0.0f, 1.0f, 1.0f, 1.0f)), false, true, env);
		const size_t left = pool.GetElementIndex(BitCastToFloat(PackCellCoords(-1.0f, 1.0f, 1.0f, 1.0f)), false, true, env);
		EXPECT_EQ(left, right);
	}

	// A read that allocates a slot resets what the evicted key left there.
	// An assignment and a read of a known key do not:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		std::vector<size_t> resets;
		pool.reset_element = [&](const size_t slot) { resets.push_back(slot); };
		pool.Initialize(2);

		const PoolIndexEnv env;
		pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		pool.GetElementIndex(BitCastToFloat(22), false, true, env);
		pool.GetElementIndex(BitCastToFloat(33), false, true, env);
		EXPECT_TRUE(resets.empty());

		const size_t evicted = pool.GetElementIndex(BitCastToFloat(44), false, false, env);
		pool.GetElementIndex(BitCastToFloat(44), false, false, env);
		EXPECT_TRUE(resets == std::vector<size_t>{evicted});
	}

	// Without element_type_switch_reset, a read that evicts a key keeps what the key left:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.element_type_switch_reset = false;
		pool.reset_expired_elements = true;
		std::vector<size_t> resets;
		pool.reset_element = [&](const size_t slot) { resets.push_back(slot); };
		pool.Initialize(1);

		const PoolIndexEnv env;
		pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		pool.GetElementIndex(BitCastToFloat(22), false, false, env);
		EXPECT_TRUE(resets.empty());
	}

	// Without reset_expired_elements, a read that takes an expired slot keeps its content.
	// The slot has a key again after that, so the next read evicts it:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.expiration_timeout_frames = 10;
		std::vector<size_t> resets;
		pool.reset_element = [&](const size_t slot) { resets.push_back(slot); };
		pool.Initialize(1);

		pool.GetElementIndex(BitCastToFloat(11), false, true, {0});
		pool.GetElementIndex(BitCastToFloat(22), false, false, {20});
		EXPECT_TRUE(resets.empty());

		pool.GetElementIndex(BitCastToFloat(33), false, false, {20});
		EXPECT_TRUE(resets == std::vector<size_t>{0});
	}

	// The same for a spatial pool, where a nearby cell keeps the content of its slot:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.allocate_slot_on_missing = true;
		pool.spatial_radius = 1;
		std::vector<size_t> resets;
		pool.reset_element = [&](const size_t slot) { resets.push_back(slot); };
		pool.Initialize(1);

		PoolIndexEnv env;
		env.frame_scale = 1.0f; // effective radius 1

		pool.GetElementIndex(BitCastToFloat(PackCellCoords(1.0f, 0.0f, 0.0f, 1.0f)), false, true, env);
		pool.GetElementIndex(BitCastToFloat(PackCellCoords(2.0f, 0.0f, 0.0f, 1.0f)), false, false, env);
		EXPECT_TRUE(resets.empty());

		pool.GetElementIndex(BitCastToFloat(PackCellCoords(50.0f, 0.0f, 0.0f, 1.0f)), false, false, env);
		EXPECT_TRUE(resets == std::vector<size_t>{0});
	}

	// An element that keeps its content through a metadata reset gets the whole timeout again:
	{
		PoolIndex pool;
		pool.expiration_timeout_frames = 10;
		pool.reset_expired_elements = true;
		std::vector<size_t> resets;
		pool.reset_element = [&](const size_t slot) { resets.push_back(slot); };
		pool.Initialize(2);

		pool.ResetSlotMetadata();
		pool.RestartExpiration(0, {5});
		pool.RestartExpiration(2, {5}); // past the end: ignored

		pool.ExpireElements({15});
		EXPECT_TRUE(resets == std::vector<size_t>{1});

		pool.ExpireElements({16}); // 16 - 5 > 10
		EXPECT_TRUE((resets == std::vector<size_t>{1, 0}));
	}

	return 0;
}
