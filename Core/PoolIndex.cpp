#include "Core/PoolIndex.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace xxmi::core {

// The frame of an element cleared by a pool reset: it expires at the next check, whatever the timeout.
static constexpr unsigned CLEARED_FRAME = NO_UPDATE_FRAME - 1;

// UINT32_MAX marks an unused slot, so an id with that bit pattern (a NaN) shares the key below it.
static uint32_t SlotKeyFromId(const float id)
{
	return std::min(BitCastToUint(id), UINT32_MAX - 1);
}

void PoolIndex::Initialize(const size_t new_pool_size)
{
	if (new_pool_size == 0)
		return;

	this->pool_size = new_pool_size;
	initialized = true;

	// Extend index cache for larger pool size.
	// Never shrink the cache to avoid reallocations at runtime.
	if (index_table.size() < new_pool_size)
		index_table.resize(new_pool_size);

	if (index_type & PoolIndexType::INDEX_TABLE_MASK || expiration_timeout_frames != UINT32_MAX)
		index_table.resize(new_pool_size);

	if (index_type & PoolIndexType::INDEX_TABLE_MASK)
	{
		if (!index_map)
			index_map = std::make_unique<FlatHashMap<uint32_t, size_t>>(new_pool_size * 2);
		last_replacement_index = new_pool_size - 1;
		RestartFifoOrder();
	}
}

// Converting a NaN or out of range float to an integer is undefined behaviour.
// Ids come from ini expressions, so a mod can produce either.
static int64_t truncate_id(const float id)
{
	constexpr float LIMIT = 9.0e18f;

	if (std::isnan(id))
		return 0;

	return static_cast<int64_t>(std::clamp(id, -LIMIT, LIMIT));
}

size_t PoolIndex::RingIndex(const float id) const
{
	if (pool_size == 0 || pool_size > static_cast<size_t>(INT64_MAX))
		return 0;

	// Signed arithmetic: an unsigned pool_size makes a negative id huge.
	const int64_t size = static_cast<int64_t>(pool_size);

	return static_cast<size_t>((truncate_id(id) % size + size) % size);
}

size_t PoolIndex::GetElementIndex(const float id, const bool use_ring_index, const bool is_assignment,
		const PoolIndexEnv &env)
{
	ExpireElements(env);

	size_t pool_index;

	// Treat pool index as RING to directly get underlying custom resource.
	switch (use_ring_index ? PoolIndexType::RING : index_type) {
	case PoolIndexType::RING:
	case PoolIndexType::STATIC:
	{
		// Allows to continuously loop through a pool
		//
		// For pool [ResourceA, ResourceB, ResourceC]
		//
		//   ResourcePoolFoo[-1] returns ResourceC pool_index (2)
		//
		//   ResourcePoolFoo[3] returns ResourceA pool_index (0)
		pool_index = RingIndex(id);

		if (expiration_timeout_frames != UINT32_MAX)
			PostponeExpiration(index_table[pool_index], is_assignment, env);

		return pool_index;
	}
	case PoolIndexType::FIFO:
	{
		// UID-based rolling FIFO indexing:
		//
		// - New UIDs are assigned a free slot, or one freed by expiration, while there is any.
		// - Existing UIDs keep their assigned slot.
		// - When the pool is full, the oldest slot assignment is overwritten.
		//
		// For pool_size of 2 [ResourcePoolFoo_0, ResourcePoolFoo_1]:
		//   ResourcePoolFoo[11] -> ResourcePoolFoo_0 (pool_index 0)
		//
		//   ResourcePoolFoo[22] -> ResourcePoolFoo_1 (pool_index 1)
		//
		//   ResourcePoolFoo[33] -> ResourcePoolFoo_0 (pool_index 0, evicts UID 11)
		//
		//   ResourcePoolFoo[22] -> ResourcePoolFoo_1 (pool_index 1, existing assignment)
		//
		//   ResourcePoolFoo[44] -> ResourcePoolFoo_1 (pool_index 1, evicts UID 22)
		const uint32_t key = SlotKeyFromId(id);

		if (index_map->find(key, pool_index))
		{
			// Return existing UID -> slot mapping

			if (expiration_timeout_frames != UINT32_MAX)
				PostponeExpiration(index_table[pool_index], is_assignment, env);

			return pool_index;
		}

		// Prevent new slot allocation on read access when `allocate_slot_on_missing` is disabled.
		if (!allocate_slot_on_missing && !is_assignment)
			return SIZE_MAX;

		pool_index = TakeNextFifoSlot();

		AllocateSlot(pool_index, key, is_assignment, env);

		return pool_index;
	}
	case PoolIndexType::SPATIAL:
	{
		// Spatial cache indexing:
		//
		// - Exact spatial cell lookup for stable objects.
		// - Nearby-cell reuse for objects that moved within spatial_radius.
		// - FIFO replacement when the cache has no suitable existing slot.
		//
		// The input ID is a spatial hash (uint32_t) bitcast to float.
		// The hash encodes quantized XYZ cell coordinates and preserves spatial locality.
		// Objects mapped to the same spatial cell share the same pool slot.
		const uint32_t spatial_hash = SlotKeyFromId(id);

		if (index_map->find(spatial_hash, pool_index))
		{
			// Fast path: exact spatial cell match.
			// The object remains associated with its existing pool slot.

			if (expiration_timeout_frames != UINT32_MAX)
				PostponeExpiration(index_table[pool_index], is_assignment, env);

			return pool_index;
		}

		// Slow path: no exact cell match.
		//
		// Search existing slots for the nearest spatial cell within the allowed radius.
		// This preserves resources for objects that moved only slightly between frames.
		//
		// Chebyshev distance is used because spatial cells form a square/cubic grid.
		// It treats all cells inside a radius-N axis-aligned cube as equally close:
		//
		//   distance = max(abs(a.x - b.x), abs(a.y - b.y), ...)
		//
		// Unlike Euclidean distance, diagonal movement does not cost more than axis-aligned movement,
		// which matches grid-cell adjacency.
		uint32_t closest_distance = UINT32_MAX;

		size_t nearest_slot = SIZE_MAX;
		size_t empty_slot = SIZE_MAX;

		const GridPos query_cell = UnpackCellCoords(spatial_hash);

		for (size_t i = 0; i < index_table.size(); ++i)
		{
			const PoolSlot& pool_slot = index_table[i];

			if (pool_slot.key == UINT32_MAX)
			{
				// UINT32_MAX indicates an unused slot.
				// Remember the first available slot for later use.
				if (empty_slot == SIZE_MAX)
					empty_slot = i;
				continue;
			}

			const GridPos slot_cell = UnpackCellCoords(pool_slot.key);

			const uint32_t d = SpatialDistanceChebyshev(query_cell, slot_cell);

			if (d < closest_distance)
			{
				closest_distance = d;
				nearest_slot = i;

				// Defensive early-out. Exact matches are normally handled by index_map.
				if (d == 0)
					break;
			}
		}

		// Scale the spatial reuse radius with frame time,
		// so the allowed cell displacement remains approximately consistent across different FPS.
		// `spatial_radius` is defined relative to a 120 FPS reference frame.
		// A longer frame therefore permits a proportionally larger cell distance.
		// The backend passes G->gFrameTime * 120.0f as env.frame_scale.
		const auto effective_radius = static_cast<uint32_t>(std::ceil(static_cast<float>(spatial_radius) * env.frame_scale));

		// Existing nearby spatial entry is a valid lookup hit.
		if (closest_distance <= effective_radius && nearest_slot != SIZE_MAX)
		{
			// Reuse the slot belonging to the closest nearby spatial cell.
			// This keeps resources stable when objects move within the radius.
			pool_index = nearest_slot;

			AssignSlot(pool_index, spatial_hash, is_assignment, env);

			return pool_index;
		}

		// No cached resource matches this lookup.
		// Prevent new slot allocation on read access when `allocate_slot_on_missing` is disabled.
		if (!allocate_slot_on_missing && !is_assignment)
			return SIZE_MAX;

		// Normal allocation path.
		if (empty_slot != SIZE_MAX)
		{
			// No nearby match found. Allocate an unused pool slot.
			pool_index = empty_slot;
		}
		else
		{
			// Pool is full and no nearby slot is suitable.
			// Evict the oldest slot using FIFO replacement order.
			pool_index = (last_replacement_index + 1) % pool_size;
			last_replacement_index = pool_index;
		}

		// Associate the selected slot with the new spatial cell.
		AllocateSlot(pool_index, spatial_hash, is_assignment, env);

		return pool_index;
	}

	default:
		assert(false);
		return SIZE_MAX;
	}
}

bool PoolIndex::RecordStaticAccess(const size_t slot, const bool is_assignment, const PoolIndexEnv &env)
{
	// copy_desc can shrink the pool below an index resolved while parsing.
	if (slot >= pool_size)
		return false;

	if (expiration_timeout_frames == UINT32_MAX)
		return is_assignment;

	if (!is_assignment && !read_refreshes_expiration)
		return false;

	ExpireElements(env);
	PostponeExpiration(index_table[slot], is_assignment, env);

	return true;
}

unsigned PoolIndex::GetLastUpdateFrame(const float id, const bool use_ring_index, const PoolIndexEnv &env)
{
	// Frames are recorded only for expiration.
	if (expiration_timeout_frames == UINT32_MAX)
		return NO_UPDATE_FRAME;

	const size_t pool_index = GetElementIndex(id, use_ring_index, false, env);

	if (pool_index == SIZE_MAX)
		return NO_UPDATE_FRAME;

	const PoolSlot& slot = index_table[pool_index];

	return slot.last_update_frame == CLEARED_FRAME ? NO_UPDATE_FRAME : slot.last_update_frame;
}

void PoolIndex::ResetSlotMetadata()
{
	// Clear slot metadata.
	if (index_type != PoolIndexType::RING || expiration_timeout_frames != UINT32_MAX) {
		for (auto &[key, last_update_frame] : index_table)
		{
			key = UINT32_MAX;
			last_update_frame = CLEARED_FRAME;
		}
	}

	// Reset index state.
	if (index_type & PoolIndexType::INDEX_TABLE_MASK) {
		last_replacement_index = index_table.empty() ? 0 : pool_size - 1;
		if (index_map)
			index_map->clear();
		RestartFifoOrder();
	}
}

void PoolIndex::RestartFifoOrder()
{
	if (index_type != PoolIndexType::FIFO)
		return;

	fifo_order.resize(pool_size);
	std::iota(fifo_order.begin(), fifo_order.end(), size_t(0));
	next_fifo_position = 0;

	MoveFreeSlotsFirst();
}

void PoolIndex::MoveFreeSlotsFirst()
{
	std::rotate(fifo_order.begin(), fifo_order.begin() + next_fifo_position, fifo_order.end());
	next_fifo_position = 0;

	std::stable_partition(fifo_order.begin(), fifo_order.end(), [this](const size_t slot) {
		return index_table[slot].key == UINT32_MAX;
	});
}

size_t PoolIndex::TakeNextFifoSlot()
{
	const size_t slot = fifo_order[next_fifo_position];
	next_fifo_position = (next_fifo_position + 1) % fifo_order.size();

	return slot;
}

void PoolIndex::RestartExpiration(const size_t slot, const PoolIndexEnv &env)
{
	if (slot < index_table.size())
		index_table[slot].last_update_frame = env.frame_no;
}

void PoolIndex::PostponeExpiration(PoolSlot& pool_slot, const bool is_assignment, const PoolIndexEnv &env) const
{
	if (!is_assignment && !read_refreshes_expiration)
		return;

	pool_slot.last_update_frame = env.frame_no;
}

bool PoolIndex::WouldExpire(const size_t slot, const PoolIndexEnv &env) const
{
	if (expiration_timeout_frames == UINT32_MAX)
		return false;

	const PoolSlot& pool_slot = index_table[slot];

	if (pool_slot.last_update_frame == UINT32_MAX)
		return false;

	return pool_slot.last_update_frame == CLEARED_FRAME
			|| env.frame_no - pool_slot.last_update_frame > expiration_timeout_frames;
}

void PoolIndex::ExpireElements(const PoolIndexEnv &env)
{
	if (expiration_timeout_frames == UINT32_MAX)
		return;

	if (last_expiration_run == env.frame_no)
		return;

	last_expiration_run = env.frame_no;

	bool freed_slot = false;

	for (size_t i = 0; i < index_table.size(); ++i)
	{
		auto &[key, last_update_frame] = index_table[i];

		if (WouldExpire(i, env))
		{
			last_update_frame = UINT32_MAX;

			if (index_type & PoolIndexType::INDEX_TABLE_MASK)
			{
				if (index_map) {
					freed_slot |= key != UINT32_MAX;
					index_map->erase(key);
					key = UINT32_MAX;
				}
			}

			if (reset_expired_elements && reset_element)
				reset_element(i);
		}
	}

	if (freed_slot && index_type == PoolIndexType::FIFO)
		MoveFreeSlotsFirst();
}

void PoolIndex::AllocateSlot(const size_t slot, const uint32_t key, const bool is_assignment, const PoolIndexEnv &env)
{
	// What a free slot holds was left by an expired element, so the option for those decides:
	const bool evicts_key = index_table[slot].key != UINT32_MAX;
	const bool reset = evicts_key ? element_type_switch_reset : reset_expired_elements;

	AssignSlot(slot, key, is_assignment, env);

	// An assignment replaces the element, but a read would return what the previous key left in it.
	if (!is_assignment && reset && reset_element)
		reset_element(slot);
}

void PoolIndex::AssignSlot(const size_t slot, const uint32_t key, const bool is_assignment, const PoolIndexEnv &env)
{
	PoolSlot& pool_slot = index_table[slot];

	if (index_type & PoolIndexType::INDEX_TABLE_MASK)
	{
		// Remove previous mapping if slot occupied
		if (pool_slot.key != UINT32_MAX)
			index_map->erase(pool_slot.key);

		// Update lookup table for keyed indexing modes
		index_map->insert(key, slot);

		// Install new mapping.
		pool_slot.key = key;
	}

	if (expiration_timeout_frames != UINT32_MAX)
		PostponeExpiration(pool_slot, is_assignment, env);
}

}
