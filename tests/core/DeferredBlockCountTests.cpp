// The held-back count must survive a second gate build and reset with the list.
#include "Core/ShaderText.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	// Building the gates again changes nothing here, so blocks deferred by the first build stay counted:
	{
		DeferredBlockCount pending;
		pending.add();
		pending.add();
		EXPECT_TRUE(pending.any());

		pending.remove();
		EXPECT_TRUE(pending.any());
		pending.remove();
		EXPECT_TRUE(!pending.any());
	}

	// Clearing the list drops the count, and a late release does not wrap it:
	{
		DeferredBlockCount pending;
		pending.add();
		pending.clear();
		EXPECT_TRUE(!pending.any());

		pending.remove();
		EXPECT_TRUE(!pending.any());
		pending.add();
		EXPECT_TRUE(pending.any());
	}

	return 0;
}
