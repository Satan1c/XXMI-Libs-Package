#include "Core/BoundSlots.h"
#include "tests/test_support.h"

#include <utility>
#include <vector>

using namespace xxmi;

int main()
{
	// A window needs both ends on 16 constants, a count, and room under the cap:
	EXPECT_TRUE(ValidConstantBufferWindow(0, 16, 4096));
	EXPECT_TRUE(ValidConstantBufferWindow(32, 4096, 4096));
	EXPECT_FALSE(ValidConstantBufferWindow(8, 16, 4096));
	EXPECT_FALSE(ValidConstantBufferWindow(0, 8, 4096));
	EXPECT_FALSE(ValidConstantBufferWindow(0, 0, 4096));
	EXPECT_FALSE(ValidConstantBufferWindow(0, 4112, 4096));

	// One invalid window drops the whole call:
	const uint32_t first[] = {0, 16, 8};
	const uint32_t count[] = {16, 4096, 16};
	EXPECT_TRUE(ValidConstantBufferWindows(2, first, count, 4096));
	EXPECT_FALSE(ValidConstantBufferWindows(3, first, count, 4096));
	EXPECT_TRUE(ValidConstantBufferWindows(0, first, count, 4096));

	// A window is bound again as it was:
	{
		const ConstantBufferWindow window = WindowToRebind(512, 256, 65536, 4096);
		EXPECT_EQ(window.offset, 512u);
		EXPECT_EQ(window.size, 256u);
		EXPECT_EQ(WindowToRebind(0, 256, 65536, 4096).size, 256u);
		// Past the end of the buffer, which D3D11 allows:
		EXPECT_EQ(WindowToRebind(512, 65536, 1024, 4096).size, 65536u);
	}

	// Whole, however it is reported; a slot shows no more than 4096 constants of a larger buffer:
	EXPECT_EQ(WindowToRebind(0, 0, 80, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(0, 80, 80, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(0, 65536, 80, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(0, 65536, 1 << 20, 4096).size, 0u);

	// The size of file data that is not a valid window, also when rounding would make it one:
	EXPECT_EQ(WindowToRebind(0, 100, 112, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(0, 264, 272, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(8, 256, 1024, 4096).size, 0u);
	EXPECT_EQ(WindowToRebind(8, 256, 1024, 4096).offset, 0u);

	// Nothing dirty means no run:
	{
		constexpr uint64_t dirty[2] = { 0, 0 };
		EXPECT_EQ(NextDirtySlot(dirty, 128, 0, true), 128u);
		EXPECT_EQ(NextDirtySlot(dirty, 128, 0, false), 0u);
	}

	// A run is the dirty slots up to the next clean one, across a word boundary:
	{
		constexpr uint64_t dirty[2] = { 0xF0ull | (3ull << 62), 0x1ull | 0x4ull };
		unsigned first = NextDirtySlot(dirty, 128, 0, true);
		EXPECT_EQ(first, 4u);
		EXPECT_EQ(NextDirtySlot(dirty, 128, first, false), 8u);

		first = NextDirtySlot(dirty, 128, 8, true);
		EXPECT_EQ(first, 62u);
		EXPECT_EQ(NextDirtySlot(dirty, 128, first, false), 65u);

		first = NextDirtySlot(dirty, 128, 65, true);
		EXPECT_EQ(first, 66u);
		EXPECT_EQ(NextDirtySlot(dirty, 128, first, false), 67u);
		EXPECT_EQ(NextDirtySlot(dirty, 128, 67, true), 128u);
	}

	// A single word mask, as the constant buffers use, ends at its slot count:
	{
		constexpr uint64_t dirty = 0x3FFFull;
		EXPECT_EQ(NextDirtySlot(&dirty, 14, 0, true), 0u);
		EXPECT_EQ(NextDirtySlot(&dirty, 14, 0, false), 14u);
	}

	// Only the slots that were not marked yet are new, so what was kept for the others stays:
	{
		uint64_t marked[2] = {};
		std::vector<std::pair<unsigned, unsigned>> runs;
		const auto add_run = [&](const unsigned first, const unsigned count) { runs.emplace_back(first, count); };

		ForEachMarkedRun(marked, 128, add_run);
		EXPECT_TRUE(runs.empty());

		MarkNewSlots(marked, 3, 2, add_run);
		MarkNewSlots(marked, 62, 4, add_run);
		EXPECT_TRUE((runs == std::vector<std::pair<unsigned, unsigned>>{ { 3, 2 }, { 62, 4 } }));

		runs.clear();
		MarkNewSlots(marked, 4, 1, add_run);
		MarkNewSlots(marked, 7, 0, add_run);
		EXPECT_TRUE(runs.empty());

		MarkNewSlots(marked, 0, 128, add_run);
		EXPECT_TRUE((runs == std::vector<std::pair<unsigned, unsigned>>{ { 0, 3 }, { 5, 57 }, { 66, 62 } }));

		runs.clear();
		ForEachMarkedRun(marked, 128, add_run);
		EXPECT_TRUE((runs == std::vector<std::pair<unsigned, unsigned>>{ { 0, 128 } }));
	}

	// Set bits are visited lowest first, and an empty word visits nothing:
	{
		unsigned seen[3] = {};
		unsigned count = 0;

		ForEachSetBit(0, [&](unsigned) { count++; });
		EXPECT_EQ(count, 0u);

		ForEachSetBit(1ull | (1ull << 5) | (1ull << 63), [&](const unsigned bit) { seen[count++] = bit; });
		EXPECT_EQ(count, 3u);
		EXPECT_EQ(seen[0], 0u);
		EXPECT_EQ(seen[1], 5u);
		EXPECT_EQ(seen[2], 63u);
	}

	return 0;
}
