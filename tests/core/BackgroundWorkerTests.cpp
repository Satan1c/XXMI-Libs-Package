#include "../../Core/Threading/BackgroundWorker.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <future>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace xxmi::core;

// A test must fail instead of hanging the run when a job never finishes.
static constexpr std::chrono::seconds TIMEOUT(10);

int main()
{
	// FIFO order:
	{
		BackgroundWorker worker;
		std::vector<int> order;
		for (int i = 0; i < 100; i++)
			worker.Post([&order, i] { order.push_back(i); });
		worker.Drain();
		assert(order.size() == 100);
		for (int i = 0; i < 100; i++)
			assert(order[i] == i);
	}

	// Drain waits for a running job:
	{
		BackgroundWorker worker;
		std::promise<void> started;
		std::atomic<bool> finished{false};
		worker.Post([&] {
			started.set_value();
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			finished = true;
		});
		assert(started.get_future().wait_for(TIMEOUT) == std::future_status::ready);
		worker.Drain();
		assert(finished);
	}

	// Busy transitions:
	{
		BackgroundWorker worker;
		assert(!worker.Busy());

		std::promise<void> started;
		std::promise<void> release;
		std::shared_future<void> release_future = release.get_future().share();
		worker.Post([&] {
			started.set_value();
			release_future.wait_for(TIMEOUT);
		});
		assert(started.get_future().wait_for(TIMEOUT) == std::future_status::ready);
		assert(worker.Busy());

		release.set_value();
		worker.Drain();
		assert(!worker.Busy());
	}

	// An exception in a job is reported and does not stop later jobs:
	{
		BackgroundWorker worker;
		std::vector<std::string> errors;
		worker.on_job_error = [&errors](const std::string &message) { errors.push_back(message); };

		bool ran_after = false;
		worker.Post([] { throw std::runtime_error("boom"); });
		worker.Post([] { throw 42; });
		worker.Post([&] { ran_after = true; });
		worker.Drain();

		assert(ran_after);
		assert(errors.size() == 2);
		assert(errors[0] == "boom");
		assert(errors[1] == "unknown exception");
	}

	// Post from inside a job:
	{
		BackgroundWorker worker;
		std::vector<int> order;
		worker.Post([&] {
			order.push_back(1);
			worker.Post([&] { order.push_back(2); });
		});
		worker.Drain();
		assert((order == std::vector<int>{1, 2}));
	}

	// The destructor runs the jobs still queued:
	{
		std::atomic<int> count{0};
		{
			BackgroundWorker worker;
			for (int i = 0; i < 10; i++)
				worker.Post([&count] { count++; });
		}
		assert(count == 10);
	}

	return 0;
}
