#pragma once

// One FIFO background thread for deferred loads.
// Shared by the opt-in async_shader_regex and async_resource_load features.
// Portable: no thread priority is set; the thread runs at the default priority.
//
// Jobs run outside the queue mutex, so a job may Post another job.
// Drain() from inside a job would wait on itself and must not be called.

#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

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
