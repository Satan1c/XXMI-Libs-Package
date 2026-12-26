// The order of the store_async copies: a fake GPU finishes copies, and the ring picks which result is read.
#include "Core/ReadbackRing.h"
#include "tests/test_support.h"

#include <array>
#include <memory>
#include <optional>
#include <vector>

using namespace xxmi;

namespace {

constexpr unsigned SLOTS = ReadbackRing::SLOT_COUNT;

struct FakeGpu {
	ReadbackRing ring;
	std::array<int, SLOTS> frame_in_slot = {};
	std::vector<unsigned> polled_slots;
	int finished_frame = -1;
	bool fails = false;

	// False when the ring is full and the copy is skipped.
	bool Copy(const int frame)
	{
		const std::optional<unsigned> slot = ring.FreeSlot();
		if (!slot)
			return false;

		frame_in_slot[*slot] = frame;
		ring.Push({ 1, 0, static_cast<float>(frame) });
		return true;
	}

	ReadbackPoll Poll(int *frame)
	{
		polled_slots.clear();

		return ring.Poll([&](const unsigned slot, const ReadbackRequest &request) {
			polled_slots.push_back(slot);

			if (fails)
				return ReadbackPoll::FAILED;
			if (frame_in_slot[slot] > finished_frame)
				return ReadbackPoll::PENDING;

			// The request belongs to the copy that is read:
			EXPECT_EQ(request.target_index, static_cast<float>(frame_in_slot[slot]));
			*frame = frame_in_slot[slot];
			return ReadbackPoll::READY;
		});
	}
};

void TestEmptyRing()
{
	FakeGpu gpu;
	int frame = -1;

	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::PENDING);
	EXPECT_TRUE(gpu.polled_slots.empty());
	EXPECT_EQ(gpu.ring.FreeSlot().value_or(SLOTS), 0u);
}

void TestNewestFinishedWins()
{
	FakeGpu gpu;
	int frame = -1;

	for (int i = 0; i < 4; i++)
		EXPECT_TRUE(gpu.Copy(i));

	gpu.finished_frame = 2;
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::READY);
	EXPECT_EQ(frame, 2);
	EXPECT_TRUE((gpu.polled_slots == std::vector<unsigned>{ 3, 2 }));

	// Copies 0 and 1 were retired with copy 2, so only copy 3 is left:
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::PENDING);
	EXPECT_TRUE((gpu.polled_slots == std::vector<unsigned>{ 3 }));

	gpu.finished_frame = 3;
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::READY);
	EXPECT_EQ(frame, 3);
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::PENDING);
}

void TestFullRingSkips()
{
	FakeGpu gpu;
	int frame = -1;

	for (int i = 0; i < static_cast<int>(SLOTS); i++)
		EXPECT_TRUE(gpu.Copy(i));

	EXPECT_FALSE(gpu.ring.FreeSlot().has_value());
	EXPECT_FALSE(gpu.Copy(100));

	// Retiring the oldest copy frees exactly its slot:
	gpu.finished_frame = 0;
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::READY);
	EXPECT_EQ(frame, 0);
	EXPECT_EQ(gpu.ring.FreeSlot().value_or(SLOTS), 0u);
	EXPECT_TRUE(gpu.Copy(6));
	EXPECT_FALSE(gpu.Copy(7));
}

void TestFramesNeverDecrease(const int delay)
{
	FakeGpu gpu;
	int last = -1;
	int reads = 0;

	for (int i = 0; i < 100; i++) {
		int frame = -1;
		gpu.finished_frame = i - delay;

		if (gpu.Poll(&frame) == ReadbackPoll::READY) {
			EXPECT_TRUE(frame > last);
			last = frame;
			reads++;
		}

		gpu.Copy(i);
	}

	EXPECT_TRUE(reads > 0);
}

void TestFailureAndClear()
{
	FakeGpu gpu;
	int frame = -1;

	gpu.ring.SetCapacity(0, 64);
	gpu.Copy(0);
	gpu.Copy(1);
	gpu.fails = true;
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::FAILED);
	EXPECT_EQ(gpu.polled_slots.size(), static_cast<size_t>(1));

	gpu.ring.Clear();
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::PENDING);
	EXPECT_TRUE(gpu.polled_slots.empty());
	EXPECT_EQ(gpu.ring.FreeSlot().value_or(SLOTS), 0u);
	EXPECT_TRUE(gpu.ring.NeedsBuffer(0, 1));

	gpu.fails = false;
	gpu.finished_frame = 5;
	EXPECT_TRUE(gpu.Copy(5));
	EXPECT_EQ(gpu.Poll(&frame), ReadbackPoll::READY);
	EXPECT_EQ(frame, 5);
}

void TestSlotGrowsOnItsOwn()
{
	ReadbackRing ring;

	EXPECT_TRUE(ring.NeedsBuffer(0, 4));
	ring.SetCapacity(0, 64);
	EXPECT_FALSE(ring.NeedsBuffer(0, 64));
	EXPECT_FALSE(ring.NeedsBuffer(0, 4));
	EXPECT_TRUE(ring.NeedsBuffer(0, 65));
	EXPECT_TRUE(ring.NeedsBuffer(1, 4));

	// A larger size in the next slot leaves the pending copy and its request alone:
	ring.Push({ 16, 4, 2.0f });
	ring.SetCapacity(1, 256);
	ring.Push({ 64, 0, 3.0f });

	const ReadbackPoll result = ring.Poll([](const unsigned slot, const ReadbackRequest &request) {
		if (slot == 1)
			return ReadbackPoll::PENDING;

		EXPECT_EQ(request.value_count, 16u);
		EXPECT_EQ(request.value_offset, 4u);
		EXPECT_EQ(request.target_index, 2.0f);
		return ReadbackPoll::READY;
	});

	EXPECT_EQ(result, ReadbackPoll::READY);
	EXPECT_FALSE(ring.NeedsBuffer(0, 64));
}

struct FakeRing {
	bool dropped = false;

	void Drop() { dropped = true; }
};

void TestEachContextHasItsOwnRing()
{
	const int command = 0;
	ContextRings<FakeRing> first, second;
	const auto first_ring = std::make_shared<FakeRing>();
	const auto second_ring = std::make_shared<FakeRing>();

	first.Add(&command, first_ring);
	EXPECT_TRUE(second.Find(&command) == nullptr);
	second.Add(&command, second_ring);

	EXPECT_TRUE(first.Find(&command) == first_ring);
	EXPECT_TRUE(second.Find(&command) == second_ring);

	// Destroying one context drops its own ring only:
	first.DropAll();
	EXPECT_TRUE(first_ring->dropped);
	EXPECT_FALSE(second_ring->dropped);
	EXPECT_TRUE(first.Find(&command) == nullptr);
	EXPECT_TRUE(second.Find(&command) == second_ring);
}

void TestReloadReleasesTheRings()
{
	const int commands[2] = {};
	ContextRings<FakeRing> context;
	auto ring = std::make_shared<FakeRing>();

	context.Add(&commands[0], ring);
	EXPECT_EQ(ring.use_count(), 1);

	// The reload destroys the command, and a new one at the same address does not find the old ring:
	ring.reset();
	EXPECT_TRUE(context.Find(&commands[0]) == nullptr);

	// The entries of destroyed commands go away with the next ring:
	ring = std::make_shared<FakeRing>();
	context.Add(&commands[1], ring);
	EXPECT_EQ(context.Size(), static_cast<size_t>(1));

	ring.reset();
	context.DropAll();
}

}

int main()
{
	TestEmptyRing();
	TestNewestFinishedWins();
	TestFullRingSkips();

	for (const int delay : { 0, 1, 3, 5, 6, 9 })
		TestFramesNeverDecrease(delay);

	TestFailureAndClear();
	TestSlotGrowsOnItsOwn();
	TestEachContextHasItsOwnRing();
	TestReloadReleasesTheRings();

	return 0;
}
