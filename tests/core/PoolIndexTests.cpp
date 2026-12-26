#include "Core/PoolIndex.h"

#include <cassert>
#include <cstddef>

using namespace xxmi::core;

int main()
{
	// RING: signed modulo:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::RING;
		pool.Initialize(3);
		assert(pool.GetPoolSize() == 3);
		assert(pool.RingIndex(3.0f) == 0);
		assert(pool.RingIndex(-1.0f) == 2);
		assert(pool.RingIndex(0.0f) == 0);
		assert(pool.GetElementIndex(4.0f, false, false, {}) == 1);
	}

	// FIFO: stable assignment, eviction, read-miss:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.Initialize(2);

		const PoolIndexEnv env;
		const size_t s0 = pool.GetElementIndex(BitCastToFloat(11), false, true, env);
		const size_t s1 = pool.GetElementIndex(BitCastToFloat(22), false, true, env);
		const size_t s2 = pool.GetElementIndex(BitCastToFloat(33), false, true, env);
		assert(s0 != s1);
		assert(s2 == s0); // evicts UID 11
		//
		// Existing assignment survives:
		assert(pool.GetElementIndex(BitCastToFloat(22), false, false, env) == s1);
		// Read miss on empty pool without allocation:
		pool.allocate_slot_on_missing = false;
		assert(pool.GetElementIndex(BitCastToFloat(44), false, false, env) == SIZE_MAX);
	}

	// SPATIAL: same cell same slot, nearby reuse, frame-time scaling:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::SPATIAL;
		pool.allocate_slot_on_missing = true;
		pool.spatial_radius = 1;
		pool.Initialize(2);

		PoolIndexEnv env;
		// effective_radius = ceil(spatial_radius * frame_scale). With
		// frame_scale 1.0 the reuse radius is 1 cell; cells 0 and 80 are 80 apart, an unambiguous miss.
		env.frame_scale = 1.0f;
		const uint32_t cell_a = PackCellCoords(0.0f, 0.0f, 0.0f, 0.125f);
		const uint32_t cell_b = PackCellCoords(0.1f, 0.0f, 0.0f, 0.125f); // same cell
		const uint32_t cell_c = PackCellCoords(10.0f, 0.0f, 0.0f, 0.125f); // far: cell 80

		const size_t ia = pool.GetElementIndex(BitCastToFloat(cell_a), false, true, env);
		const size_t ib = pool.GetElementIndex(BitCastToFloat(cell_b), false, true, env);
		const size_t ic = pool.GetElementIndex(BitCastToFloat(cell_c), false, true, env);
		assert(ia == ib);
		assert(ic != ia);
		assert(ic == 1); // second slot

		// Exact cell hit ignores radius:
		const size_t ia2 = pool.GetElementIndex(BitCastToFloat(cell_a), false, false, env);
		assert(ia2 == ia);

		// Read inside radius hits, outside misses (no allocation):
		pool.allocate_slot_on_missing = false;
		const size_t near_hit = pool.GetElementIndex(BitCastToFloat(cell_b), false, false, env);
		assert(near_hit == ia);
		const size_t far_miss = pool.GetElementIndex(BitCastToFloat(PackCellCoords(20.0f, 0.0f, 0.0f, 0.125f)), false, false, env);
		assert(far_miss == SIZE_MAX); // cell 160, 80 from both occupied slots
	}

	// Expiry: dedup per frame, timeout erases keyed slots:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.allocate_slot_on_missing = true;
		pool.expiration_timeout_frames = 10;
		size_t reset_count = 0;
		pool.reset_expired_elements = true;
		pool.reset_element = [&](size_t) { reset_count++; };
		pool.Initialize(2);

		PoolIndexEnv env;
		env.frame_no = 100;
		const size_t s = pool.GetElementIndex(BitCastToFloat(7), false, true, env);
		assert(s != SIZE_MAX);
		assert(pool.GetLastUpdateFrame(BitCastToFloat(7), false, env) == 100);

		env.frame_no = 105; // not yet expired
		assert(pool.GetElementIndex(BitCastToFloat(7), false, false, env) == s);
		assert(reset_count == 0);

		env.frame_no = 200; // 200 - 100 > 10: expire
		//
		// Any index call runs expiry. Both slots are free now,
		// and the fresh UID lands in the never used one rather than the just-freed one:
		const size_t other = pool.GetElementIndex(BitCastToFloat(9), false, true, env);
		assert(other != SIZE_MAX);
		assert(reset_count == 1);
		assert(other == 1);
		assert(pool.GetLastUpdateFrame(BitCastToFloat(9), false, env) == 200);
	}

	// FIFO: an expired slot is taken before a live one is evicted, and eviction stays oldest first:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(4);

		const auto assign = [&pool](const uint32_t key, const unsigned frame_no) {
			PoolIndexEnv env;
			env.frame_no = frame_no;
			return pool.GetElementIndex(BitCastToFloat(key), false, true, env);
		};

		for (uint32_t key = 0; key < 4; ++key)
			assert(assign(key, 1) == key);

		// Only key 2 is not renewed, so it expires at frame 12:
		for (const uint32_t key : { 0u, 1u, 3u })
			assert(assign(key, 8) == key);

		assert(assign(10, 12) == 2);
		for (const uint32_t key : { 0u, 1u, 3u })
			assert(assign(key, 12) == key);

		// The pool is full again. The slot taken last is evicted last:
		assert(assign(11, 12) == 0);
		assert(assign(12, 12) == 1);
		assert(assign(13, 12) == 3);
		assert(assign(14, 12) == 2);
	}

	// FIFO: growing the pool adds free slots, which go before the live ones:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::FIFO;
		pool.Initialize(1);
		assert(pool.GetElementIndex(BitCastToFloat(11), false, true, {}) == 0);

		pool.Initialize(2);
		assert(pool.GetElementIndex(BitCastToFloat(22), false, true, {}) == 1);
		assert(pool.GetElementIndex(BitCastToFloat(33), false, true, {}) == 0);

		pool.ResetSlotMetadata();
		assert(pool.GetElementIndex(BitCastToFloat(44), false, true, {}) == 0);
	}

	// Read refresh: without read_refreshes_expiration reads don't postpone:
	{
		PoolIndex pool;
		pool.index_type = PoolIndexType::RING;
		pool.expiration_timeout_frames = 10;
		pool.Initialize(3);

		PoolIndexEnv env;
		env.frame_no = 50;
		pool.GetElementIndex(0.0f, false, true, env);
		assert(pool.GetLastUpdateFrame(0.0f, false, env) == 50);

		env.frame_no = 60;
		pool.GetElementIndex(0.0f, false, false, env); // read, no postpone
		assert(pool.GetLastUpdateFrame(0.0f, false, env) == 50);
	}
}
