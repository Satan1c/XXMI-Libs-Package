#include "Core/Threading/Threading.h"
#include <cstdio>
#include <exception>
#include <utility>

namespace xxmi::core {

BackgroundWorker::~BackgroundWorker()
{
	{
		const std::lock_guard lock(mutex);
		stopping = true;
	}
	work_ready.notify_one();

	if (thread.joinable())
		thread.join();
}

void BackgroundWorker::Post(Job job)
{
	{
		const std::lock_guard lock(mutex);
		queue.push_back(std::move(job));
		if (!thread.joinable())
			thread = std::thread(&BackgroundWorker::Run, this);
	}
	work_ready.notify_one();
}

void BackgroundWorker::Drain()
{
	std::unique_lock lock(mutex);
	idle.wait(lock, [this] { return queue.empty() && !running_job; });
}

bool BackgroundWorker::Busy() const
{
	const std::lock_guard lock(mutex);
	return !queue.empty() || running_job;
}

void BackgroundWorker::Run()
{
	std::unique_lock lock(mutex);

	for (;;)
	{
		work_ready.wait(lock, [this] { return stopping || !queue.empty(); });
		if (queue.empty())
			return;

		Job job = std::move(queue.front());
		queue.pop_front();
		running_job = true;

		lock.unlock();
		RunJob(job);
		job = nullptr;
		lock.lock();

		running_job = false;
		if (queue.empty())
			idle.notify_all();
	}
}

void BackgroundWorker::RunJob(const Job &job) const
{
	try
	{
		job();
	}
	catch (const std::exception &e)
	{
		ReportError(e.what());
	}
	catch (...)
	{
		ReportError("unknown exception");
	}
}

void BackgroundWorker::ReportError(const std::string &message) const
{
	if (on_job_error)
		on_job_error(message);
	else
		std::fprintf(stderr, "BackgroundWorker: job failed: %s\n", message.c_str());
}

BackgroundWorker &background_worker()
{
	static auto *instance = new BackgroundWorker();
	return *instance;
}

} // namespace xxmi::core
