#pragma once

#include <bit>
#include <cstdint>

namespace xxmi {

// A constant buffer window is given in constants:
// both ends are multiples of 16 of them, and the count is not zero.
inline bool ValidConstantBufferWindow(const uint32_t first, const uint32_t count, const uint32_t max_elements)
{
	return !(first % 16) && !(count % 16) && count && count <= max_elements;
}

// The first slot at or after `from` that is dirty, or clean when want_dirty is false.
// slot_count when there is none.
inline unsigned NextDirtySlot(const uint64_t *dirty, const unsigned slot_count, unsigned from, const bool want_dirty)
{
	for (; from < slot_count; from++) {
		const uint64_t word = want_dirty ? dirty[from / 64] : ~dirty[from / 64];
		const uint64_t rest = word >> (from % 64);

		if (!rest) {
			from |= 63; // Nothing wanted in what is left of this word
			continue;
		}

		if (rest & 1)
			return from;
	}

	return slot_count;
}

// Calls visit with the index of each set bit, lowest first.
template <typename Visit>
void ForEachSetBit(uint64_t bits, Visit visit)
{
	for (; bits; bits &= bits - 1)
		visit(static_cast<unsigned>(std::countr_zero(bits)));
}

} // namespace xxmi
