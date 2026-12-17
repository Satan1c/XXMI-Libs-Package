#include "../../Core/Threading/PendingResult.h"

#include <cassert>
#include <chrono>
#include <string>
#include <thread>

using namespace xxmi::core;
using Status = PendingResult<std::string>::TakeStatus;

int main()
{
	// Nothing to take until the job completes:
	{
		PendingResult<std::string> pending;
		std::string out = "untouched";
		assert(pending.Take(1, &out) == Status::PENDING);
		assert(out == "untouched");
	}

	// Ready tells a completed result from a running job, and is false again once taken:
	{
		PendingResult<std::string> pending;
		std::string out;
		assert(!pending.Ready());
		pending.Complete(1, "patched");
		assert(pending.Ready());
		pending.Take(1, &out);
		assert(!pending.Ready());
	}

	// A completed result is taken once, then reads as consumed:
	{
		PendingResult<std::string> pending;
		std::string out;
		pending.Complete(7, "patched");
		assert(pending.Take(7, &out) == Status::TAKEN);
		assert(out == "patched");
		assert(pending.Take(7, &out) == Status::CONSUMED);
	}

	// A result from another epoch is dropped and not retried:
	{
		PendingResult<std::string> pending;
		std::string out = "untouched";
		pending.Complete(7, "old rules");
		assert(pending.Take(8, &out) == Status::STALE);
		assert(out == "untouched");
		assert(pending.Take(7, &out) == Status::CONSUMED);
	}

	// A job completing on another thread is seen by the polling thread:
	{
		PendingResult<std::string> pending;
		std::string out;
		std::thread job([&pending] {
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			pending.Complete(3, "from the worker");
		});

		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		Status status = pending.Take(3, &out);
		while (status == Status::PENDING && std::chrono::steady_clock::now() < deadline) {
			std::this_thread::yield();
			status = pending.Take(3, &out);
		}
		job.join();

		assert(status == Status::TAKEN);
		assert(out == "from the worker");
	}

	return 0;
}
