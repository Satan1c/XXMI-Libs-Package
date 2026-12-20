// tests/core/SoundMathTests.cpp
#include "Core/Sound/Sound.h"
#include "tests/test_support.h"

#include <limits>

using namespace xxmi::core;

static void test_offset_to_sample()
{
	uint32_t sample = 99;

	EXPECT_TRUE(offset_to_sample(500.0, 48000, 96000, &sample));
	EXPECT_EQ(sample, 24000u);

	EXPECT_TRUE(offset_to_sample(0.0, 44100, 10, &sample));
	EXPECT_EQ(sample, 0u);

	// The last sample is inside the sound, the length itself is not:
	EXPECT_TRUE(offset_to_sample(1999.0, 48000, 96000, &sample));
	EXPECT_FALSE(offset_to_sample(2000.0, 48000, 96000, &sample));
	EXPECT_FALSE(offset_to_sample(3000.0, 48000, 96000, &sample));
}

static void test_offset_rejects_what_cannot_be_cast()
{
	uint32_t sample = 99;

	EXPECT_FALSE(offset_to_sample(-1.0, 48000, 96000, &sample));
	EXPECT_FALSE(offset_to_sample(std::numeric_limits<double>::quiet_NaN(), 48000, 96000, &sample));
	EXPECT_FALSE(offset_to_sample(std::numeric_limits<double>::infinity(), 48000, 96000, &sample));
	EXPECT_FALSE(offset_to_sample(1e300, 48000, 96000, &sample));
	EXPECT_EQ(sample, 99u); // Untouched on failure
}

static void test_track_position()
{
	// A voice that had played 1000 samples before this start, now at 49000:
	EXPECT_TRUE(track_position_ms(0.0, 49000, 1000, 48000) == 1000.0);
	EXPECT_TRUE(track_position_ms(500.0, 49000, 1000, 48000) == 1500.0);

	// Keeps counting past the length of a looping sound:
	EXPECT_TRUE(track_position_ms(0.0, 480000, 0, 48000) == 10000.0);
}

static void expect_region(const LoopRegion file_region, const bool loop, const uint32_t play_begin, const LoopRegion expected)
{
	const LoopRegion region = usable_loop_region(file_region, loop, play_begin, 1000);

	EXPECT_EQ(region.begin, expected.begin);
	EXPECT_EQ(region.length, expected.length);
}

static void test_usable_loop_region()
{
	const LoopRegion none = {0, 0};
	const LoopRegion middle = {100, 200};

	expect_region(none, true, 0, none);
	expect_region(middle, true, 0, middle);
	expect_region(middle, true, 299, middle);
	expect_region({600, 400}, true, 0, {600, 400});

	// A play that does not loop:
	expect_region(middle, false, 0, none);

	// A region outside the data, including one whose end is before its start,
	// which the wav reader turns into a huge length:
	expect_region({600, 401}, true, 0, none);
	expect_region({1000, 1}, true, 0, none);
	expect_region({500, 0xFFFFFF00u}, true, 0, none);
	expect_region({100, 0}, true, 0, none);

	// A start offset at or past the end of the region:
	expect_region(middle, true, 300, none);
	expect_region(middle, true, 900, none);
}

static void test_speed_to_octaves()
{
	EXPECT_TRUE(speed_to_octaves(1.0f) == 0.0f);
	EXPECT_TRUE(speed_to_octaves(2.0f) == 1.0f);
	EXPECT_TRUE(speed_to_octaves(0.5f) == -1.0f);
}

static void test_clamp_sound_value()
{
	ClampedSoundValue result = clamp_sound_value(1.5f, 1.0f, 0.5f, 2.0f);
	EXPECT_TRUE(result.value == 1.5f && result.clamp == SoundClamp::IN_RANGE);

	// The bounds themselves are in range:
	result = clamp_sound_value(0.5f, 1.0f, 0.5f, 2.0f);
	EXPECT_TRUE(result.value == 0.5f && result.clamp == SoundClamp::IN_RANGE);

	result = clamp_sound_value(0.1f, 1.0f, 0.5f, 2.0f);
	EXPECT_TRUE(result.value == 0.5f && result.clamp == SoundClamp::CLAMPED);

	result = clamp_sound_value(9.0f, 1.0f, 0.5f, 2.0f);
	EXPECT_TRUE(result.value == 2.0f && result.clamp == SoundClamp::CLAMPED);

	result = clamp_sound_value(std::numeric_limits<float>::quiet_NaN(), 1.0f, 0.5f, 2.0f);
	EXPECT_TRUE(result.value == 1.0f && result.clamp == SoundClamp::NOT_A_NUMBER);
}

int main()
{
	test_offset_to_sample();
	test_offset_rejects_what_cannot_be_cast();
	test_track_position();
	test_usable_loop_region();
	test_speed_to_octaves();
	test_clamp_sound_value();
	return 0;
}
