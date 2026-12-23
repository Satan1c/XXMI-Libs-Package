#pragma once

#include <algorithm>
#include <array>
#include <climits>

namespace xxmi {

// The last value the game bound to each slot of one kind.
// A value owns what it refers to, so replacing it or clearing the table releases that.
template <typename Value, unsigned SlotCount>
class GameBindingTable {
public:
	// value_at(i) is what the game bound to slot first + i.
	template <typename ValueAt>
	void Set(const unsigned first, const unsigned count, ValueAt value_at)
	{
		// D3D11 drops a call that reaches past the last slot, so none of it is recorded.
		if (first > SlotCount || count > SlotCount - first)
			return;

		for (unsigned i = 0; i < count; i++)
			values[first + i] = value_at(i);

		used = std::max(used, first + count);
	}

	const Value &Get(const unsigned slot) const
	{
		static const Value empty{};

		return slot < SlotCount ? values[slot] : empty;
	}

	template <typename Predicate>
	void ClearIf(Predicate predicate)
	{
		for (unsigned i = 0; i < used; i++) {
			if (predicate(values[i]))
				values[i] = Value{};
		}
	}

	void Clear()
	{
		std::fill_n(values.begin(), used, Value{});
		used = 0;
	}

private:
	std::array<Value, SlotCount> values{};
	// One past the highest slot set since the table was last cleared: clearing walks no further.
	unsigned used = 0;
};

// D3D11 takes both ends of a constant buffer window in multiples of this many constants.
constexpr unsigned kConstantBufferWindowStep = 16;

// Whether D3D11 applies a XXSetConstantBuffers1 call with these windows.
// Two null arrays bind the buffers whole, a single one drops the call.
// A count of 0 passes, unlike in ValidConstantBufferWindow:
// the tracker reads a doubtful slot back from the context, which this table cannot do.
inline bool AppliesConstantBufferWindows(const unsigned count, const unsigned *first_constants,
		const unsigned *constant_counts, const unsigned max_constants)
{
	if (!first_constants || !constant_counts)
		return !first_constants && !constant_counts;

	for (unsigned i = 0; i < count; i++) {
		const bool aligned = first_constants[i] % kConstantBufferWindowStep == 0
			&& constant_counts[i] % kConstantBufferWindowStep == 0;

		if (!aligned || constant_counts[i] > max_constants)
			return false;
	}

	return true;
}

// The slot with the smallest distance, the lowest one on a tie; UINT_MAX when none is within the limit.
template <typename DistanceOf>
unsigned ClosestSlot(const unsigned slot_count, const unsigned max_distance, DistanceOf distance_of)
{
	unsigned closest = UINT_MAX;
	unsigned closest_distance = max_distance + 1;

	for (unsigned slot = 0; slot < slot_count; slot++) {
		const unsigned distance = distance_of(slot);

		if (distance < closest_distance) {
			closest = slot;
			closest_distance = distance;
		}
	}

	return closest;
}

}
