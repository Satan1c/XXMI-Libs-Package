#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>
#include "Core/Containers.h"
#include "Core/Hash.h"
#include "Common/EnumName.h"
#include <mutex>
#include <utility>

// Pool indexing half of Graphics/DirectX11/Commands/CommandList.h's CustomResourcePool,
// moved here from Resources/D3D11CustomResource.cpp. Ring index math,
// per-slot key bookkeeping, and expiry are pure index logic;
// resource/variable creation stays in the backend,
// and hooks in here through the CreateResource and ResetElement callbacks.
//
// Frame time, frame number, and the spatial scale factor are supplied per call
// (BackendClock) so Core reads no globals.



namespace xxmi::core {

enum class PoolIndexType : uint8_t {
	INVALID          = 0b00000000,

	// Direct Index Types
	RING             = 0b00000001,
	STATIC           = 0b00000010,

	// Index Table Based Types
	FIFO             = 0b00000100,
	SPATIAL          = 0b00001000,

	INDEX_TABLE_MASK = 0b00001100,

	// Keyed by filters, not by index; the index math does not apply.
	FILTER           = 0b00010000,
};
SENSIBLE_ENUM(PoolIndexType)

// Every element holds a resource, a variable and an index slot, and pool_size comes from an ini file.
inline constexpr size_t MAX_POOL_SIZE = 65536;

inline size_t limit_pool_size(const int requested)
{
	return std::min(static_cast<size_t>(requested), MAX_POOL_SIZE);
}

// The frame of an element that was never updated, or whose last update expired:
inline constexpr unsigned NO_UPDATE_FRAME = UINT32_MAX;

struct PoolSlot
{
	uint32_t key = UINT32_MAX;
	unsigned last_update_frame = NO_UPDATE_FRAME;
};

// Everything the index math needs from the outside world.
// All frame-derived values are pushed in per call so the core stays free of globals:
// BackendClock supplies them (globals.h frame_no / gFrameTime in the backend).
struct PoolIndexEnv
{
	unsigned frame_no = 0;
	// spatial_radius * frame_time * 120: G->gFrameTime * 120.0f in the backend.
	float frame_scale = 0.0f;
};

class PoolIndex
{
public:
	// Called when a slot expires and reset_expired_elements is set, and when a read allocates a slot for a new key:
	// element_type_switch_reset covers a slot taken from another key, reset_expired_elements a free one.
	// The backend resets the element's resource and/or variable there.
	std::function<void(size_t)> reset_element;

	PoolIndexType index_type = PoolIndexType::RING;
	bool lazy_initialization = true;
	bool element_type_switch_reset = true;
	bool allocate_slot_on_missing = false;
	unsigned expiration_timeout_frames = UINT32_MAX;
	bool reset_expired_elements = false;
	bool read_refreshes_expiration = false;
	uint32_t spatial_radius = 0;

	void Initialize(size_t new_pool_size);

	[[nodiscard]] size_t RingIndex(float id) const;
	size_t GetElementIndex(float id, bool use_ring_index, bool is_assignment,
			const PoolIndexEnv &env);
	// For an element whose index was resolved while parsing, called each time a command accesses it.
	// Returns whether the access updated the element, as an assignment does even without expiration:
	bool RecordStaticAccess(size_t slot, bool is_assignment, const PoolIndexEnv &env);

	// Pool size or SIZE_MAX when never initialized:
	[[nodiscard]] size_t GetPoolSize() const { return initialized ? pool_size : SIZE_MAX; }
	// NO_UPDATE_FRAME also for a key that no element is assigned to, and for a pool without expiration:
	unsigned GetLastUpdateFrame(float id, bool use_ring_index, const PoolIndexEnv &env);

	void ResetSlotMetadata();
	// For an element that keeps its content through ResetSlotMetadata, which would expire it at the next check:
	void RestartExpiration(size_t slot, const PoolIndexEnv &env);

	// Whether ExpireElements run now would expire the slot, without expiring it:
	[[nodiscard]] bool WouldExpire(size_t slot, const PoolIndexEnv &env) const;
	// Run by every lookup; public so a caller that reads slots without a lookup can expire them first:
	void ExpireElements(const PoolIndexEnv &env);

private:
	size_t pool_size = 0;
	bool initialized = false;

	std::vector<PoolSlot> index_table;
	std::unique_ptr<FlatHashMap<uint32_t, size_t>> index_map;
	size_t last_replacement_index = 0;
	unsigned last_expiration_run = UINT32_MAX;

	// FIFO: every slot, in the order new keys take them from next_fifo_position on, wrapping at the end.
	// Free slots come first, then the oldest assignment. A slot just taken is the last in that order.
	std::vector<size_t> fifo_order;
	size_t next_fifo_position = 0;

	void RestartFifoOrder();
	void MoveFreeSlotsFirst();
	size_t TakeNextFifoSlot();

	void PostponeExpiration(PoolSlot& pool_slot, bool is_assignment, const PoolIndexEnv &env) const;
	// Gives the slot to a key that is new to the pool:
	void AllocateSlot(size_t slot, uint32_t key, bool is_assignment, const PoolIndexEnv &env);
	void AssignSlot(size_t slot, uint32_t key, bool is_assignment, const PoolIndexEnv &env);
};

}

namespace xxmi::core {

// The index tables and elements of one pool behind a lock of their own.
// The lock is a leaf: its holder calls nothing outside the pool,
// and the only lock it takes is the writer lock of the pool's filter key table, whose holders never take this one.
// A resize moves the elements, so an operation returns copies and never a reference into the tables.
template <typename Element>
class PoolSlots {
public:
	struct Tables {
		PoolIndex index;
		std::vector<Element> elements;
		size_t size = 0;

		// The elements never shrink, so that they keep what they hold when the pool grows again.
		void Resize(const size_t new_size)
		{
			size = new_size;

			if (elements.size() < new_size)
				elements.resize(new_size);
		}
	};

	// Lets configure set the index up, then resizes the tables to match.
	// One locked step: in between, a lookup would pair new settings with tables of the old size.
	template <typename Configure>
	void Rebuild(const size_t new_size, Configure &&configure)
	{
		Locked([new_size, &configure](Tables &tables) {
			configure(tables);
			tables.Resize(new_size);
			tables.index.Initialize(new_size);
		});
	}

	template <typename Operation>
	auto Locked(Operation &&operation)
	{
		const std::lock_guard lock(mutex);

		return std::forward<Operation>(operation)(tables);
	}

private:
	std::mutex mutex;
	Tables tables;
};

}
