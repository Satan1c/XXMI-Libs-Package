#include "../../Core/Threading/AsyncApplyBudget.h"

#include <atomic>
#include <cassert>

using namespace xxmi::core;

int main()
{
	// No limit never defers:
	{
		AsyncApplyBudget budget;

		for (int i = 0; i < 100; i++)
			assert(budget.begin());
		assert(budget.applied() == 100);
		assert(budget.deferred() == 0);
	}

	// Applies past the limit are deferred, and each refusal is counted:
	{
		AsyncApplyBudget budget;
		budget.set_limit(2);

		assert(budget.begin());
		assert(budget.begin());
		assert(!budget.begin());
		assert(!budget.begin());
		assert(budget.applied() == 2);
		assert(budget.deferred() == 2);
	}

	// reset_frame clears both counts and frees the budget again:
	{
		AsyncApplyBudget budget;
		budget.set_limit(1);

		assert(budget.begin());
		assert(!budget.begin());
		budget.reset_frame();

		assert(budget.applied() == 0);
		assert(budget.deferred() == 0);
		assert(budget.begin());
		assert(!budget.begin());
	}

	// A group counts once at admission; its other members follow without a check, even over the limit:
	{
		AsyncApplyBudget budget;
		std::atomic<bool> group{false};
		std::atomic<bool> other{false};
		budget.set_limit(1);

		assert(budget.begin(&group));
		assert(budget.begin(&group));
		assert(budget.begin(&group));
		assert(budget.applied() == 1);

		assert(!budget.begin(&other));
		assert(!other.load());
		assert(budget.deferred() == 1);
	}

	// A group refused for lack of budget is not admitted, and gets in on a later frame:
	{
		AsyncApplyBudget budget;
		std::atomic<bool> group{false};
		budget.set_limit(1);

		assert(budget.begin());
		assert(!budget.begin(&group));
		assert(!group.load());

		budget.reset_frame();
		assert(budget.begin(&group));
		assert(group.load());
	}

	return 0;
}
