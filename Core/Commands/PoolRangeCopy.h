#pragma once

// Pure ring-order math for pool range copies, moved from
// Graphics/DirectX11/Commands/CommandList.cpp (PoolRangeCopyOperation::CopyOrder).
// The command itself stays in the backend: it drives per-element copies
// through ResourceCopyOperation (J-2).

#include <cstddef>

namespace xxmi::core {

enum class PoolRangeCopyOrder { FORWARD, BACKWARD, NONE, INVALID };

// Within one pool a later element may be the source of an earlier write, or the reverse,
// and indices wrap around the ring, so the distance is taken modulo the pool size.
// ResolveRange() has rejected an empty pool and a range larger than its pool.
// ring_index(src)/ring_index(dst) supply the wrapped indices (PoolIndex::RingIndex);
// warn receives the wrap-onto-itself message (the backend routes it to LogOverlayW).
inline PoolRangeCopyOrder PoolRangeCopyOrderFor(
	const size_t pool_size,
	const size_t dst_first_wrapped,
	const size_t src_first_wrapped,
	const unsigned count,
	void (*warn)(void*) = nullptr,
	void *warn_context = nullptr)
{
	// Ring indices are below size, so the sum cannot wrap the unsigned type:
	const size_t distance = (dst_first_wrapped + pool_size - src_first_wrapped) % pool_size;

	// The range is copied onto itself:
	if (distance == 0)
		return PoolRangeCopyOrder::NONE;

	// The destination starts after the end of the source:
	if (distance >= count)
		return PoolRangeCopyOrder::FORWARD;

	// The destination also overlaps the source from the other side of the ring,
	// so any order reads an element after it was overwritten:
	if (pool_size - distance < count) {
		if (warn)
			warn(warn_context);
		return PoolRangeCopyOrder::INVALID;
	}

	// The destination starts inside the source:
	return PoolRangeCopyOrder::BACKWARD;
}

}
