#pragma once

// A set of background jobs whose results become visible together.
// Each member has its own PendingResult slot, but a member only reads as ready once every member's job has completed:
// a failed job completes with its failure value like any other, so one bad file never holds the rest back.
//
// A group belongs to the configuration that built it.
// Dropping the owners' references orphans it: its jobs complete into the orphan, and a rebuilt group has its own counter.

#include "PendingResult.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace xxmi::core {

template <class T>
class PendingGroup
{
public:
	using TakeStatus = typename PendingResult<T>::TakeStatus;

	explicit PendingGroup(size_t members) : slots(members) {}

	size_t Size() const { return slots.size(); }

	// True for the first caller only: that caller posts the jobs of every member.
	bool TryStart() { return !started.exchange(true); }

	// Called once per member, by its job.
	void Complete(size_t member, uint64_t epoch, T value)
	{
		slots[member].Complete(epoch, std::move(value));
		completed.fetch_add(1, std::memory_order_release);
	}

	bool AllComplete() const { return completed.load(std::memory_order_acquire) == slots.size(); }

	// Set by the budget once the group's first member is let through, so the rest follow.
	std::atomic<bool> *Admission() { return &admitted; }

	TakeStatus Take(size_t member, uint64_t current_epoch, T *out)
	{
		if (!AllComplete())
			return TakeStatus::PENDING;

		return slots[member].Take(current_epoch, out);
	}

private:
	std::vector<PendingResult<T>> slots;
	std::atomic<size_t> completed{0};
	std::atomic<bool> started{false};
	std::atomic<bool> admitted{false};
};

} // namespace xxmi::core
