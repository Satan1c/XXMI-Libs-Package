// The frames a play gets from its file: where it starts, where it ends and how it loops.
#include "Core/Sound/PlayReader.h"
#include "tests/support/FakeStream.h"
#include "tests/test_support.h"

#include <limits>

using namespace xxmi::core;

static PlayReader open_play(const FakeFile &file, const double start_ms = 0.0, const bool loop = false)
{
	return PlayReader(std::make_unique<FakeStream>(file), start_ms, loop);
}

// Reads in pieces that never line up with the length of the sound.
static Frames read_play(PlayReader &play, const size_t frames)
{
	constexpr size_t piece_frames = 7;
	Frames all;

	while (all.size() < frames) {
		Frames piece(std::min(piece_frames, frames - all.size()));
		const size_t count = play.Read(reinterpret_cast<uint8_t *>(piece.data()), piece.size());

		all.insert(all.end(), piece.begin(), piece.begin() + count);

		if (count < piece.size())
			break;
	}

	return all;
}

static void check_play(const FakeFile &file, const double start_ms, const bool loop, const Frames &expected)
{
	PlayReader play = open_play(file, start_ms, loop);

	// A play that ends is asked for more than it has.
	const size_t wanted = loop ? expected.size() : expected.size() + 10;

	EXPECT_TRUE(read_play(play, wanted) == expected);
}

static void test_a_play_ends_with_the_sound()
{
	check_play({.frames = 100}, 0.0, false, frame_range(0, 100));
	check_play({.frames = 100}, 40.0, false, frame_range(40, 100));
	check_play({.frames = 100}, 99.0, false, frame_range(99, 100));
	check_play({.frames = 100, .loop_region = {10, 20}}, 0.0, false, frame_range(0, 100));
}

static void test_a_start_outside_plays_from_the_start()
{
	for (const bool header_gives_length : {true, false}) {
		const FakeFile file = {.frames = 100, .header_gives_length = header_gives_length};

		for (const double start_ms : {100.0, 101.0, 1e12, -1.0, std::numeric_limits<double>::quiet_NaN()}) {
			EXPECT_EQ(open_play(file, start_ms).StartMs(), 0.0);
			check_play(file, start_ms, false, frame_range(0, 100));
		}

		EXPECT_EQ(open_play(file, 99.5).StartMs(), 99.5);
		check_play(file, 99.5, false, frame_range(99, 100));
	}
}

static void test_a_loop_misses_and_repeats_no_frame()
{
	const Frames whole = frame_range(0, 100);

	check_play({.frames = 100}, 0.0, true, join({whole, whole, whole}));
	check_play({.frames = 100}, 40.0, true, join({frame_range(40, 100), whole, whole}));
	check_play({.frames = 1}, 0.0, true, Frames(50, 0));
}

static void test_a_loop_region_repeats_as_in_memory()
{
	const FakeFile file = {.frames = 100, .loop_region = {10, 20}};
	const Frames region = frame_range(10, 30);

	check_play(file, 0.0, true, join({frame_range(0, 30), region, region}));
	check_play(file, 15.0, true, join({frame_range(15, 30), region, region}));

	// XAudio2 takes no region that ends before the play begins or after the sound does.
	check_play(file, 30.0, true, join({frame_range(30, 100), frame_range(0, 100)}));
	check_play({.frames = 100, .loop_region = {90, 11}}, 0.0, true, join({frame_range(0, 100), frame_range(0, 100)}));
}

static void test_an_empty_sound_ends()
{
	for (const bool loop : {false, true}) {
		for (const bool header_gives_length : {true, false}) {
			PlayReader play = open_play({.frames = 0, .header_gives_length = header_gives_length}, 0.0, loop);
			EXPECT_TRUE(read_play(play, 10).empty());
		}
	}
}

int main()
{
	test_a_play_ends_with_the_sound();
	test_a_start_outside_plays_from_the_start();
	test_a_loop_misses_and_repeats_no_frame();
	test_a_loop_region_repeats_as_in_memory();
	test_an_empty_sound_ends();

	return 0;
}
