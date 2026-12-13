#pragma once

// A per-frame time budget for applying finished background results (async_shader_regex, async_resource_load).
// A burst of results then spreads over several frames instead of landing in one.
//
// An apply is deferred once the frame's applies have used up the limit, except that the first apply of a frame always runs, so progress is guaranteed.
// A deferred apply must behave exactly as if its result had not finished yet.
// A group of results is admitted as a whole: once its first member is let through, the rest follow without a check, though their time still counts.
//
// Applies can run on any context's thread, so the counters are atomics; the limit is only written on a config reload.

#include <atomic>
#include <chrono>
#include <cstdint>

namespace xxmi::core {

class AsyncApplyBudget
{
public:
	using Clock = std::chrono::steady_clock;

	// Charges the time between start() and its destruction.
	// An unlimited budget never reads the clock.
	class Timer
	{
	public:
		Timer() = default;
		Timer(const Timer&) = delete;
		Timer &operator=(const Timer&) = delete;
		~Timer()
		{
			if (budget)
				budget->charge(Clock::now() - began);
		}

		void start(AsyncApplyBudget *target)
		{
			if (!target->limited())
				return;

			budget = target;
			began = Clock::now();
		}

	private:
		AsyncApplyBudget *budget = nullptr;
		Clock::time_point began;
	};

	// Milliseconds per frame; 0 means unlimited.
	void set_limit_ms(double ms) { limit_ns = static_cast<int64_t>(ms * 1e6); }

	bool limited() const { return limit_ns.load(std::memory_order_relaxed) > 0; }

	// True when an apply may run now; a refusal is counted as a deferral.
	// group_admitted is the flag of the apply's group, if it has one.
	bool begin(std::atomic<bool> *group_admitted = nullptr)
	{
		if (!admit(group_admitted)) {
			deferred_count++;
			return false;
		}

		applied_count++;
		return true;
	}

	void charge(Clock::duration spent)
	{
		spent_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(spent).count();
	}

	void reset_frame()
	{
		spent_ns = 0;
		applied_count = 0;
		deferred_count = 0;
	}

	unsigned applied() const { return applied_count; }
	unsigned deferred() const { return deferred_count; }

private:
	bool admit(std::atomic<bool> *group_admitted)
	{
		const int64_t limit = limit_ns;

		if (limit <= 0 || applied_count == 0 || spent_ns < limit)
			return mark_admitted(group_admitted);

		return group_admitted && group_admitted->load();
	}

	static bool mark_admitted(std::atomic<bool> *group_admitted)
	{
		if (group_admitted)
			group_admitted->store(true);

		return true;
	}

	std::atomic<int64_t> limit_ns{0};
	std::atomic<int64_t> spent_ns{0};
	std::atomic<unsigned> applied_count{0};
	std::atomic<unsigned> deferred_count{0};
};

} // namespace xxmi::core
