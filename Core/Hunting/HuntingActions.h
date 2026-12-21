#pragma once

#include "Core/State/CoreState.h"
#include <iterator>
#include <set>
#include <cstdint>

namespace xxmi::hunting {

// Key bindings only act while hunting is fully enabled, not soft disabled.
inline bool HuntingEnabled(const HuntingState &hunting)
{
	return hunting.hunting == HUNTING_MODE_ENABLED;
}

}

namespace xxmi::hunting {

// How a selection step ended, so the caller can pick its log line.
enum class CycleOutcome {
	EMPTY,
	TRAVERSED,
	SEEKED,
	STARTED,
};

// Steps to the item after the selection, wrapping to the first.
// A selection missing from the set starts at the first item.
// With seek_nearest it starts at the first item not below the selection instead:
// buffer hashes age out of the set, so a stale selection should land beside its old place.
// An empty set leaves the selection untouched.
// The caller must hold the hunting lock.
template <typename ItemType>
CycleOutcome SelectNext(const std::set<ItemType> &visited, ItemType &selected, int &selected_pos, const bool seek_nearest)
{
	if (visited.empty())
		return CycleOutcome::EMPTY;

	auto loc = visited.find(selected);

	if (loc != visited.end()) {
		++loc;

		if (loc != visited.end()) {
			++selected_pos;
			selected = *loc;
		} else {
			selected_pos = 0;
			selected = *visited.begin();
		}

		return CycleOutcome::TRAVERSED;
	}

	if (seek_nearest) {
		auto it = visited.lower_bound(selected);

		if (it == visited.end()) {
			it = visited.begin();
			selected_pos = 0;
		} else {
			selected_pos = static_cast<int>(std::distance(visited.begin(), it));
		}

		selected = *it;

		return CycleOutcome::SEEKED;
	}

	selected_pos = 0;
	selected = *visited.begin();

	return CycleOutcome::STARTED;
}

// Steps to the item before the selection, wrapping to the last.
// A selection missing from the set starts at the last item.
// With seek_nearest it starts at the last item below the selection instead.
// An empty set leaves the selection untouched.
// The caller must hold the hunting lock.
template <typename ItemType>
CycleOutcome SelectPrev(const std::set<ItemType> &visited, ItemType &selected, int &selected_pos, const bool seek_nearest)
{
	if (visited.empty())
		return CycleOutcome::EMPTY;

	const int last_pos = static_cast<int>(visited.size()) - 1;

	auto loc = visited.find(selected);

	if (loc != visited.end()) {
		if (loc != visited.begin()) {
			--selected_pos;
			--loc;
			selected = *loc;
		} else {
			selected_pos = last_pos;
			selected = *std::prev(visited.end());
		}

		return CycleOutcome::TRAVERSED;
	}

	if (seek_nearest) {
		auto it = visited.lower_bound(selected);

		if (it == visited.begin()) {
			it = std::prev(visited.end());
			selected_pos = last_pos;
		} else {
			--it;
			selected_pos = static_cast<int>(std::distance(visited.begin(), it));
		}

		selected = *it;

		return CycleOutcome::SEEKED;
	}

	selected_pos = last_pos;
	selected = *std::prev(visited.end());

	return CycleOutcome::STARTED;
}

}

namespace xxmi::hunting {

// Starts over with a fresh set of visited buffers and shaders.
// The caller must hold the hunting lock.
void TimeoutHuntingBuffers(HuntingState &hunting);

// Drops the visited vertex and index buffers not seen for overlay_buffer_hash_lifetime frames.
// The caller must hold the hunting lock.
void PurgeStaleVisitedBuffers(HuntingState &hunting, unsigned frame_no);

}

namespace xxmi::hunting {

// Called per draw and per buffer bind, so these stay inline.
// The caller must hold the hunting lock.
inline void RegisterVisitedIndexBufferNoLock(HuntingState &hunting, const unsigned frame_no, const uint32_t hash)
{
	if (!hash || hash == UINT32_MAX)
		return;

	hunting.mVisitedIndexBuffers.insert(hash);

	if (hunting.overlay_buffer_hash_lifetime >= 0)
		hunting.mVisitedIndexBuffersLastSeenFrame[hash] = frame_no;
}

inline void RegisterVisitedVertexBufferNoLock(HuntingState &hunting, const unsigned frame_no, const uint32_t hash, const uint32_t slot_id)
{
	if (!hash || hash == UINT32_MAX)
		return;

	if (hunting.gSelectedVertexBufferSlotId != -1 && slot_id != static_cast<uint32_t>(hunting.gSelectedVertexBufferSlotId))
		return;

	hunting.mVisitedVertexBuffers.insert(hash);

	if (hunting.overlay_buffer_hash_lifetime >= 0)
		hunting.mVisitedVertexBuffersLastSeenFrame[hash] = frame_no;
}

}

namespace xxmi::hunting {

// Input callbacks (xxmi::InputCallback); none of them use their private_data.
void ToggleHunting(void *private_data);
void DisableFix(void *private_data);
void EnableFix(void *private_data);
void DisableDeferred(void *private_data);
void EnableDeferred(void *private_data);

}

namespace xxmi::hunting {

// Input callback: steps to the next marking mode, wrapping back to the first.
void NextMarkingMode(void *private_data);

}

namespace xxmi::hunting {

// Input callbacks: private_data is the tune value index, 0 to 3.
void TuneUp(void *private_data);
void TuneDown(void *private_data);

}
