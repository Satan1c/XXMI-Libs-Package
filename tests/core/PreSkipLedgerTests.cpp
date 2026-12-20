// A gate that skips one run of a section must make the post list skip exactly one run.
#include "Core/Runtime/ScriptRuntime.h"
#include "tests/test_support.h"

#include <vector>

using namespace xxmi;

int main()
{
	const int gate = 0;
	const void *const key = &gate;

	// A skipped pre run is taken once by the post run that follows it:
	{
		PreSkips skips;
		note_pre_skip(skips, key, true);

		EXPECT_TRUE(take_pre_skip(skips, key));
		EXPECT_TRUE(!take_pre_skip(skips, key));
	}

	// One skipped and one ready run in either order leave one skip, so the post list runs once:
	{
		PreSkips skips;
		note_pre_skip(skips, key, true);
		note_pre_skip(skips, key, false);

		EXPECT_TRUE(take_pre_skip(skips, key));
		EXPECT_TRUE(!take_pre_skip(skips, key));

		note_pre_skip(skips, key, false);
		note_pre_skip(skips, key, true);

		EXPECT_TRUE(take_pre_skip(skips, key));
		EXPECT_TRUE(!take_pre_skip(skips, key));
	}

	// Two skipped runs make the post list skip twice:
	{
		PreSkips skips;
		note_pre_skip(skips, key, true);
		note_pre_skip(skips, key, true);

		EXPECT_TRUE(take_pre_skip(skips, key));
		EXPECT_TRUE(take_pre_skip(skips, key));
		EXPECT_TRUE(!take_pre_skip(skips, key));
	}

	// Another gate's skip is not taken:
	{
		const int other = 0;
		PreSkips skips;
		note_pre_skip(skips, &other, true);

		EXPECT_TRUE(!take_pre_skip(skips, key));
	}

	return 0;
}
