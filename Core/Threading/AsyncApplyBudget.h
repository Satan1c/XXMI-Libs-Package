#pragma once

// A per-frame cap on applying finished background results (async_shader_regex, async_resource_load).
// A burst of results then spreads over several frames instead of landing in one.
//
// An apply is deferred once the frame has applied the limit's worth of results.
// A deferred apply must behave exactly as if its result had not finished yet.
// A group of results counts once, when its first member is admitted; the rest follow without a check.
//
// Applies can run on any context's thread, so the counters are atomics; the limit is only written on a config reload.
// Racing applies may overshoot the limit by a few, which is harmless for a pacing aid.

#include <atomic>

namespace xxmi::core {

class AsyncApplyBudget
{
public:
	// Applies per frame; 0 means unlimited.
	void set_limit(const unsigned applies) { limit = applies; }

	// True when an apply may run now; a refusal is counted as a deferral.
	// group_admitted is the flag of the apply's group, if it has one.
	bool begin(std::atomic<bool> *group_admitted = nullptr)
	{
		if (group_admitted && group_admitted->load())
			return true;

		if (!admit()) {
			++deferred_count;
			return false;
		}

		if (group_admitted)
			group_admitted->store(true);
		++applied_count;
		return true;
	}

	void reset_frame()
	{
		applied_count = 0;
		deferred_count = 0;
	}

	unsigned applied() const { return applied_count; }
	unsigned deferred() const { return deferred_count; }

private:
	bool admit() const
	{
		const unsigned max = limit;

		return max == 0 || applied_count < max;
	}

	std::atomic<unsigned> limit{0};
	std::atomic<unsigned> applied_count{0};
	std::atomic<unsigned> deferred_count{0};
};

} // namespace xxmi::core
