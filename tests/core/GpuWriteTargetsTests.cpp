#include "Core/BoundSlots.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

struct Fake { int id; };

Fake a{1}, b{2}, c{3};

void *const pa = &a;
void *const pb = &b;
void *const pc = &c;

unsigned Count(const GpuWriteTargets &targets, const GpuWriteCategory category)
{
	void *out[GpuWriteTargets::kMaxSlots];
	return targets.Gather(category, out);
}

}

int main()
{
	// Nothing is listed to begin with:
	{
		const GpuWriteTargets targets;

		EXPECT_FALSE(targets.Any());
		EXPECT_FALSE(targets.Any(GpuWriteCategory::COMPUTE));
		EXPECT_EQ(Count(targets, GpuWriteCategory::OUTPUT_MERGER), 0u);
	}

	// A range lists what it binds, and a category keeps its own entries:
	{
		GpuWriteTargets targets;
		void *in[2] = { pa, nullptr };
		void *other[1] = { pb };

		targets.SetRange(GpuWriteCategory::COMPUTE, 3, 2, in);
		targets.SetRange(GpuWriteCategory::STREAM_OUTPUT, 0, 1, other);

		EXPECT_TRUE(targets.Any());
		EXPECT_TRUE(targets.Any(GpuWriteCategory::COMPUTE));
		EXPECT_FALSE(targets.Any(GpuWriteCategory::OUTPUT_MERGER));

		void *out[GpuWriteTargets::kMaxSlots];
		EXPECT_EQ(targets.Gather(GpuWriteCategory::COMPUTE, out), 1u);
		EXPECT_TRUE(out[0] == pa);
		EXPECT_EQ(targets.Gather(GpuWriteCategory::STREAM_OUTPUT, out), 1u);
		EXPECT_TRUE(out[0] == pb);
	}

	// A later range replaces only its own slots, and a null array unbinds them:
	{
		GpuWriteTargets targets;
		void *first[3] = { pa, pb, pc };
		void *second[1] = { pc };

		targets.SetRange(GpuWriteCategory::OUTPUT_MERGER, 0, 3, first);
		targets.SetRange(GpuWriteCategory::OUTPUT_MERGER, 1, 1, second);

		void *out[GpuWriteTargets::kMaxSlots];
		EXPECT_EQ(targets.Gather(GpuWriteCategory::OUTPUT_MERGER, out), 3u);
		EXPECT_TRUE(out[0] == pa);
		EXPECT_TRUE(out[1] == pc);
		EXPECT_TRUE(out[2] == pc);

		targets.SetRange(GpuWriteCategory::OUTPUT_MERGER, 0, 2, nullptr);
		EXPECT_EQ(targets.Gather(GpuWriteCategory::OUTPUT_MERGER, out), 1u);
		EXPECT_TRUE(out[0] == pc);
	}

	// A range running off the category is clamped to it:
	{
		GpuWriteTargets targets;
		void *in[6] = { pa, pa, pa, pa, pa, pa };

		targets.SetRange(GpuWriteCategory::STREAM_OUTPUT, 2, 6, in);
		EXPECT_EQ(Count(targets, GpuWriteCategory::STREAM_OUTPUT), 2u);

		targets.SetRange(GpuWriteCategory::RENDER_TARGET, 6, 6, in);
		EXPECT_EQ(Count(targets, GpuWriteCategory::RENDER_TARGET), 2u);

		targets.SetRange(GpuWriteCategory::COMPUTE, GpuWriteTargets::kMaxSlots, 1, in);
		EXPECT_FALSE(targets.Any(GpuWriteCategory::COMPUTE));
	}

	// A render target is listed on its own, whatever happens to the UAVs that share its slots:
	{
		GpuWriteTargets targets;
		void *in[1] = { pa };

		targets.SetRange(GpuWriteCategory::RENDER_TARGET, 0, 1, in);
		targets.SetRange(GpuWriteCategory::OUTPUT_MERGER, 0, 1, nullptr);

		EXPECT_TRUE(targets.Any());
		EXPECT_TRUE(targets.Any(GpuWriteCategory::RENDER_TARGET));
		EXPECT_FALSE(targets.Any(GpuWriteCategory::OUTPUT_MERGER));

		targets.ClearAll();
		EXPECT_FALSE(targets.Any());
	}

	// Clearing a category leaves the others, and clearing all empties the list:
	{
		GpuWriteTargets targets;
		void *in[1] = { pa };

		targets.SetRange(GpuWriteCategory::COMPUTE, 0, 1, in);
		targets.SetRange(GpuWriteCategory::OUTPUT_MERGER, 0, 1, in);

		targets.Clear(GpuWriteCategory::COMPUTE);
		EXPECT_FALSE(targets.Any(GpuWriteCategory::COMPUTE));
		EXPECT_TRUE(targets.Any(GpuWriteCategory::OUTPUT_MERGER));
		EXPECT_TRUE(targets.Any());

		targets.ClearAll();
		EXPECT_FALSE(targets.Any());
	}

	return 0;
}
