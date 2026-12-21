#pragma once

#include <cstdint>
#include <mutex>
#include <utility>
#include <atomic>
#include <cstddef>
#include <vector>
#include <condition_variable>
#include <deque>
#include <functional>
#include <string>
#include <thread>

// The hand-off of one background job's result to the thread that posted it.
// The owner creates it when it posts the job and drops it once the result is taken (or it no longer cares).
// A job that outlives the owner's reference completes into an orphan nobody reads, so resetting the owner never races the job.
//
// epoch says which configuration the job computed against:
// a result is only handed over when the consumer's current epoch still equals it.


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
		const std::lock_guard lock(mutex);

		result = std::move(value);
		result_epoch = epoch;
		state = State::READY;
	}

	// True once the job has completed, until the result is taken.
	bool Ready() const
	{
		const std::lock_guard lock(mutex);

		return state == State::READY;
	}

	TakeStatus Take(const uint64_t current_epoch, T *out)
	{
		const std::lock_guard lock(mutex);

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

// A set of background jobs whose results become visible together.
// Each member has its own PendingResult slot, but a member only reads as ready once every member's job has completed:
// a failed job completes with its failure value like any other, so one bad file never holds the rest back.
//
// A group belongs to the configuration that built it.
// Dropping the owners' references orphans it: its jobs complete into the orphan, and a rebuilt group has its own counter.



namespace xxmi::core {

template <class T>
class PendingGroup
{
public:
	using TakeStatus = PendingResult<T>::TakeStatus;

	explicit PendingGroup(const size_t members) : slots(members) {}

	size_t Size() const { return slots.size(); }

	// True for the first caller only: that caller posts the jobs of every member.
	bool TryStart() { return !started.exchange(true); }

	// Called once per member, by its job.
	void Complete(const size_t member, const uint64_t epoch, T value)
	{
		slots[member].Complete(epoch, std::move(value));
		completed.fetch_add(1, std::memory_order_release);
	}

	bool AllComplete() const { return completed.load(std::memory_order_acquire) == slots.size(); }

	// Set by the budget once the group's first member is let through, so the rest follow.
	std::atomic<bool> *Admission() { return &admitted; }

	TakeStatus Take(const size_t member, const uint64_t current_epoch, T *out)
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

// A per-frame cap on applying finished background results (async_shader_regex, async_resource_load).
// A burst of results then spreads over several frames instead of landing in one.
//
// An apply is deferred once the frame has applied the limit's worth of results.
// A deferred apply must behave exactly as if its result had not finished yet.
// A group of results counts once, when its first member is admitted; the rest follow without a check.
//
// Applies can run on any context's thread, so the counters are atomics; the limit is only written on a config reload.
// Racing applies may overshoot the limit by a few, which is harmless for a pacing aid.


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

// One FIFO background thread for deferred loads.
// Shared by the opt-in async_shader_regex and async_resource_load features.
// Portable: no thread priority is set; the thread runs at the default priority.
//
// Jobs run outside the queue mutex, so a job may Post another job.
// Drain() from inside a job would wait on itself and must not be called.


namespace xxmi::core {

class BackgroundWorker
{
public:
	using Job = std::function<void()>;

	// Receives the what() text of an exception that escaped a job.
	// Set before the first Post; when unset the text goes to stderr.
	std::function<void(const std::string &)> on_job_error;

	BackgroundWorker() = default;
	BackgroundWorker(const BackgroundWorker &) = delete;
	BackgroundWorker &operator=(const BackgroundWorker &) = delete;

	// Runs the jobs still queued, then stops and joins the thread.
	~BackgroundWorker();

	// Starts the thread on the first call.
	void Post(Job job);

	// Blocks until the queue is empty and no job is running.
	void Drain();

	bool Busy() const;

private:
	void Run();
	void RunJob(const Job &job) const;
	void ReportError(const std::string &message) const;

	mutable std::mutex mutex;
	std::condition_variable work_ready;
	std::condition_variable idle;
	std::deque<Job> queue;
	std::thread thread;
	bool running_job = false;
	bool stopping = false;
};

// Heap instance that is never deleted, so its thread lives until process exit:
// DllMain cannot join a thread under the loader lock,
// and a joinable std::thread destroyed at static destruction calls std::terminate.
BackgroundWorker &background_worker();

} // namespace xxmi::core
