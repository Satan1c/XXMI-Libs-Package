#pragma once

// The hand-off of one background job's result to the thread that posted it.
// The owner creates it when it posts the job and drops it once the result is taken (or it no longer cares).
// A job that outlives the owner's reference completes into an orphan nobody reads, so resetting the owner never races the job.
//
// epoch says which configuration the job computed against:
// a result is only handed over when the consumer's current epoch still equals it.

#include <cstdint>
#include <mutex>
#include <utility>

namespace xxmi::core {

template <class T>
class PendingResult
{
public:
	enum class TakeStatus {
		PENDING,  // the job has not completed
		TAKEN,    // *out holds the result
		STALE,    // completed against another epoch; the result was discarded
		CONSUMED, // an earlier call already took or discarded it
	};

	// Called once, by the job.
	void Complete(const uint64_t epoch, T value)
	{
		std::lock_guard<std::mutex> lock(mutex);

		result = std::move(value);
		result_epoch = epoch;
		state = State::READY;
	}

	// True once the job has completed, until the result is taken.
	bool Ready() const
	{
		std::lock_guard<std::mutex> lock(mutex);

		return state == State::READY;
	}

	TakeStatus Take(const uint64_t current_epoch, T *out)
	{
		std::lock_guard<std::mutex> lock(mutex);

		if (state == State::PENDING)
			return TakeStatus::PENDING;
		if (state == State::CONSUMED)
			return TakeStatus::CONSUMED;

		state = State::CONSUMED;
		if (result_epoch != current_epoch)
			return TakeStatus::STALE;

		*out = std::move(result);
		return TakeStatus::TAKEN;
	}

private:
	enum class State { PENDING, READY, CONSUMED };

	mutable std::mutex mutex;
	State state = State::PENDING;
	uint64_t result_epoch = 0;
	T result{};
};

} // namespace xxmi::core
