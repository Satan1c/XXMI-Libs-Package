// Only a line that missed in enough frames, and matched in none, warns, and it warns once.
#include "Core/UnmatchedWarning.h"
#include "tests/test_support.h"

using namespace xxmi;

static unsigned CountWarnings(UnmatchedWarning &warning, const unsigned first_frame, const unsigned frames)
{
	unsigned warnings = 0;

	for (unsigned i = 0; i < frames; i++)
		warnings += warning.Record(false, first_frame + i) ? 1 : 0;

	return warnings;
}

int main()
{
	constexpr unsigned FRAME_COUNT = UnmatchedWarning::FRAME_COUNT;

	// The warning comes with the last of the frames, and never again:
	{
		UnmatchedWarning warning;
		EXPECT_EQ(CountWarnings(warning, 0, FRAME_COUNT - 1), 0u);
		EXPECT_FALSE(warning.IsSettled());

		EXPECT_EQ(CountWarnings(warning, FRAME_COUNT - 1, 1), 1u);
		EXPECT_TRUE(warning.IsSettled());
		EXPECT_EQ(CountWarnings(warning, FRAME_COUNT, FRAME_COUNT * 2), 0u);
	}

	// Many draws of one frame count as one miss:
	{
		UnmatchedWarning warning;
		for (unsigned draw = 0; draw < FRAME_COUNT * 2; draw++)
			EXPECT_FALSE(warning.Record(false, 7));
		EXPECT_FALSE(warning.IsSettled());
	}

	// One match among the misses is enough to stay quiet:
	{
		UnmatchedWarning warning;
		EXPECT_EQ(CountWarnings(warning, 0, FRAME_COUNT - 1), 0u);
		EXPECT_FALSE(warning.Record(true, FRAME_COUNT - 1));
		EXPECT_TRUE(warning.IsSettled());
		EXPECT_EQ(CountWarnings(warning, FRAME_COUNT, FRAME_COUNT * 2), 0u);
	}

	return 0;
}
