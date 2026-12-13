#include "../../Core/Threading/AsyncApplyBudget.h"

#include <atomic>
#include <cassert>
#include <chrono>
#include <thread>

using namespace xxmi::core;
using std::chrono::milliseconds;

int main()
{
	// No limit never defers, however much time is charged:
	{
		AsyncApplyBudget budget;

		assert(!budget.limited());
		for (int i = 0; i < 5; i++) {
			assert(budget.begin());
			budget.charge(milliseconds(1000));
		}
		assert(budget.applied() == 5);
		assert(budget.deferred() == 0);
	}

	// An apply over the limit defers the next one:
	{
		AsyncApplyBudget budget;
		budget.set_limit_ms(2);

		assert(budget.begin());
		budget.charge(milliseconds(1));
		assert(budget.begin());
		budget.charge(milliseconds(1));
		assert(!budget.begin());
		assert(!budget.begin());
		assert(budget.applied() == 2);
		assert(budget.deferred() == 2);
	}

	// The first apply of a frame runs even when it alone is over the limit:
	{
		AsyncApplyBudget budget;
		budget.set_limit_ms(1);

		assert(budget.begin());
		budget.charge(milliseconds(50));
		assert(!budget.begin());

		budget.reset_frame();
		assert(budget.begin());
	}

	// reset_frame clears the spent time and both counts:
	{
		AsyncApplyBudget budget;
		budget.set_limit_ms(1);

		budget.begin();
		budget.charge(milliseconds(5));
		budget.begin();
		budget.reset_frame();

		assert(budget.applied() == 0);
		assert(budget.deferred() == 0);
		assert(budget.begin());
		assert(budget.begin());
	}

	// Once a group's first member is let through, the rest follow over the limit, and their time still counts:
	{
		AsyncApplyBudget budget;
		std::atomic<bool> group{false};
		std::atomic<bool> other{false};
		budget.set_limit_ms(1);

		assert(budget.begin(&group));
		budget.charge(milliseconds(10));
		assert(budget.begin(&group));
		budget.charge(milliseconds(10));
		assert(budget.begin(&group));

		assert(!budget.begin(&other));
		assert(!other.load());
		assert(budget.applied() == 3);
		assert(budget.deferred() == 1);
	}

	// A group refused for lack of budget is not admitted:
	{
		AsyncApplyBudget budget;
		std::atomic<bool> group{false};
		budget.set_limit_ms(1);

		assert(budget.begin());
		budget.charge(milliseconds(10));
		assert(!budget.begin(&group));
		assert(!group.load());

		budget.reset_frame();
		assert(budget.begin(&group));
		assert(group.load());
	}

	// A timer charges its apply only when a limit is set:
	{
		AsyncApplyBudget budget;
		budget.set_limit_ms(1);

		assert(budget.begin());
		{
			AsyncApplyBudget::Timer timer;
			timer.start(&budget);
			std::this_thread::sleep_for(milliseconds(5));
		}
		assert(!budget.begin());

		AsyncApplyBudget unlimited;
		assert(unlimited.begin());
		{
			AsyncApplyBudget::Timer timer;
			timer.start(&unlimited);
			std::this_thread::sleep_for(milliseconds(5));
		}
		assert(unlimited.begin());
	}

	return 0;
}
