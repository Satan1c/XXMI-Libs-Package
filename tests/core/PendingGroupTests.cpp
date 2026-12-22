#include "Core/Threading/Threading.h"

#include <cassert>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

using namespace xxmi::core;
using Group = PendingGroup<std::string>;
using Status = Group::TakeStatus;

int main()
{
	// No member is ready until every member has completed:
	{
		Group group(3);
		std::string out = "untouched";

		group.Complete(0, 1, "head");
		group.Complete(2, 1, "body");
		assert(!group.AllComplete());
		assert(group.Take(0, 1, &out) == Status::PENDING);
		assert(group.Take(2, 1, &out) == Status::PENDING);
		assert(out == "untouched");

		group.Complete(1, 1, "hair");
		assert(group.AllComplete());
		assert(group.Take(1, 1, &out) == Status::TAKEN);
		assert(out == "hair");
		assert(group.Take(0, 1, &out) == Status::TAKEN);
		assert(out == "head");
		assert(group.Take(0, 1, &out) == Status::CONSUMED);
	}

	// A failed member completes like any other, with its failure value:
	{
		Group group(2);
		std::string out;

		group.Complete(0, 1, "");
		assert(group.Take(1, 1, &out) == Status::PENDING);

		group.Complete(1, 1, "bytes");
		assert(group.Take(1, 1, &out) == Status::TAKEN);
		assert(out == "bytes");
		assert(group.Take(0, 1, &out) == Status::TAKEN);
		assert(out.empty());
	}

	// An orphaned group completes into itself and never reports to its replacement:
	{
		const auto old_group = std::make_shared<Group>(2);
		const auto new_group = std::make_shared<Group>(2);
		std::string out = "untouched";

		old_group->Complete(0, 1, "old");
		old_group->Complete(1, 1, "old");
		assert(old_group->AllComplete());

		assert(!new_group->AllComplete());
		assert(new_group->Take(0, 1, &out) == Status::PENDING);
		assert(out == "untouched");

		new_group->Complete(0, 1, "new");
		assert(!new_group->AllComplete());
	}

	// A single-member group behaves like a lone PendingResult:
	{
		Group group(1);
		std::string out = "untouched";

		assert(group.Take(0, 1, &out) == Status::PENDING);
		group.Complete(0, 1, "patched");
		assert(group.Take(0, 1, &out) == Status::TAKEN);
		assert(out == "patched");
		assert(group.Take(0, 1, &out) == Status::CONSUMED);

		Group stale(1);
		stale.Complete(0, 7, "old");
		assert(stale.Take(0, 8, &out) == Status::STALE);
	}

	// Only the first caller gets to post the group's jobs:
	{
		Group group(2);
		assert(group.TryStart());
		assert(!group.TryStart());
	}

	// Jobs completing on another thread are seen by the polling thread:
	{
		Group group(2);
		std::string out;
		std::thread first([&group] { group.Complete(0, 1, "a"); });
		std::thread second([&group] {
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
			group.Complete(1, 1, "b");
		});

		const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
		while (!group.AllComplete() && std::chrono::steady_clock::now() < deadline)
			std::this_thread::yield();
		first.join();
		second.join();

		assert(group.Take(0, 1, &out) == Status::TAKEN);
		assert(out == "a");
		assert(group.Take(1, 1, &out) == Status::TAKEN);
		assert(out == "b");
	}

	return 0;
}
