#pragma once

#include <cstdint>

#include "../State/HuntingState.h"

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
