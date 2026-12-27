// A streamed sound with a negative start: its silence, its clock, and what happens to it when the disk is slow.
#include "Core/Sound/SilentStart.h"
#include "tests/support/StreamPlayer.h"

#include <limits>

using namespace xxmi::core;

constexpr double infinity = std::numeric_limits<double>::infinity();

static Frames silent_frames(const size_t count, const uint32_t sample = 0)
{
	return Frames(count, sample);
}

static FakeFile file_with_rate(const uint32_t frames, const uint32_t rate)
{
	FakeFile file = {.frames = frames};
	file.format.sample_rate = rate;
	return file;
}

static void check_the_clock_through_zero(const uint32_t rate, const double start_ms, const size_t silence)
{
	constexpr double tolerance_ms = 1e-6;
	const size_t step_frames = rate / 60;
	const double step_ms = step_frames * 1000.0 / rate;
	const uint32_t song_frames = 3 * rate;
	Player player(file_with_rate(song_frames, rate));

	player.Play(start_ms);
	EXPECT_EQ(player.sound.PositionMs(), start_ms);

	player.Advance();
	double before = player.sound.PositionMs();
	EXPECT_TRUE(before >= start_ms && before - start_ms < 1000.0 / rate + tolerance_ms);

	while (player.voice->heard.size() < silence + rate) {
		EXPECT_EQ(player.voice->Play(step_frames), step_frames);
		player.Advance();

		const double now = player.sound.PositionMs();
		EXPECT_TRUE(now > before);
		EXPECT_TRUE(now - before < step_ms + tolerance_ms);
		before = now;
	}

	const auto heard = static_cast<uint32_t>(player.voice->heard.size() - silence);
	EXPECT_TRUE(player.voice->heard == join({silent_frames(silence), frame_range(0, heard)}));
	EXPECT_EQ(player.sound.PositionMs(), heard * 1000.0 / rate);
}

static void test_the_clock_runs_through_zero_into_the_sound()
{
	check_the_clock_through_zero(44100, -1800.0, 79380);
	check_the_clock_through_zero(48000, -1800.0, 86400);
}

static void test_a_start_between_two_frames_rounds_the_silence_down()
{
	check_the_clock_through_zero(44100, -1234.567, 54444);
	check_the_clock_through_zero(48000, -1234.567, 59259);
	check_the_clock_through_zero(44100, -0.01, 0);
	check_the_clock_through_zero(48000, -0.01, 0);
}

static void test_the_first_frame_of_the_sound_is_at_exactly_zero()
{
	Player player(file_with_rate(44100, 44100));
	player.PlayLoaded(-1234.567);

	player.voice->Play(54443);
	EXPECT_TRUE(player.sound.PositionMs() < 0.0);

	player.voice->Play(1);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);
	EXPECT_TRUE(player.voice->heard == silent_frames(54444));

	player.voice->Play(1);
	EXPECT_EQ(player.voice->heard.back(), uint32_t{0});
	player.voice->Play(1);
	EXPECT_EQ(player.voice->heard.back(), uint32_t{1});
}

static void test_the_silence_plays_before_the_file_is_opened()
{
	Player player({.frames = 3000});

	player.host.on_open = [&] {
		EXPECT_TRUE(player.voice->running);
		EXPECT_EQ(FakeStream::live.load(), 0);
		EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);

		// One second of silence, and the rest from the same memory.
		EXPECT_EQ(player.voice->queue.size(), size_t{2});
		EXPECT_EQ(player.voice->queue[0].frames, size_t{1000});
		EXPECT_EQ(player.voice->queue[1].frames, size_t{800});
		EXPECT_TRUE(player.voice->queue[0].samples == player.voice->queue[1].samples);
	};

	player.Play(-1800.0);
	EXPECT_TRUE(player.sound.Status() == SoundStatus::LOADING);
	EXPECT_EQ(player.host.opens.load(), 0);

	EXPECT_TRUE(player.Advance());
	EXPECT_EQ(player.host.opens.load(), 1);
	EXPECT_EQ(player.voice->queue.size(), 2 + stream_buffer_count);
	EXPECT_TRUE(player.host.starts_outside.empty());
	EXPECT_TRUE(player.host.silences_cut.empty());
}

static void test_an_open_that_ends_during_the_silence_delays_nothing()
{
	Player player({.frames = 3000});
	player.host.on_open = [&] { player.voice->Play(500); };

	player.PlayLoaded(-1800.0);
	EXPECT_EQ(player.sound.PositionMs(), -1300.0);

	player.Hear(1300 + 200);
	EXPECT_EQ(player.sound.PositionMs(), 200.0);
	EXPECT_TRUE(player.voice->heard == join({silent_frames(1800), frame_range(0, 200)}));
}

static void test_an_open_slower_than_the_silence_waits_at_zero()
{
	Player player({.frames = 3000});

	player.host.on_open = [&] {
		EXPECT_EQ(player.voice->Play(5000), size_t{1800});
		EXPECT_EQ(player.sound.PositionMs(), 0.0);
		EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);
	};

	player.PlayLoaded(-1800.0);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);

	player.Hear(3000);
	EXPECT_TRUE(player.voice->heard == join({silent_frames(1800), frame_range(0, 3000)}));
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
}

static void check_it_failed_at(const Player &player, const double position_ms, const std::string &reason)
{
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FAILED);
	EXPECT_EQ(player.sound.PositionMs(), position_ms);
	EXPECT_TRUE(player.host.failures == std::vector<std::string>{"SoundTest: " + reason});
	check_nothing_is_open();
}

static void test_a_failure_during_the_silence_stops_it()
{
	Player missing({.frames = 3000});
	missing.host.on_open = [&] {
		missing.voice->Play(600);
		throw std::runtime_error("the file is gone");
	};

	missing.Play(-1800.0);
	EXPECT_FALSE(missing.Advance());
	check_it_failed_at(missing, -1200.0, "the file is gone");

	Player unreadable({.frames = 3000, .failing_frame = 0});
	unreadable.host.on_open = [&] { unreadable.voice->Play(700); };

	unreadable.Play(-1800.0);
	EXPECT_FALSE(unreadable.Advance());
	check_it_failed_at(unreadable, -1100.0, "the disk is gone");
}

static void test_a_file_with_another_format_fails()
{
	Player player({.frames = 3000});
	player.host.file.format.sample_rate = 2 * fake_rate;

	player.Play(-1800.0);
	EXPECT_FALSE(player.Advance());
	check_it_failed_at(player, -1800.0, "its sample rate, channels or sample format changed since the ini was loaded");
}

static void test_a_voice_that_does_not_start_holds_the_start()
{
	Player player({.frames = 3000});
	player.Play(-1800.0);
	player.voice->refuse_start = true;

	EXPECT_FALSE(player.Advance());
	EXPECT_EQ(player.host.opens.load(), 0);
	check_it_failed_at(player, -1800.0, "the voice does not start");
}

static void test_a_stop_during_the_silence_releases_everything()
{
	Player player({.frames = 3000});
	player.PlayLoaded(-1800.0);
	player.Hear(500);

	player.sound.Stop();
	EXPECT_EQ(player.voice->Play(10), size_t{0});
	EXPECT_TRUE(player.sound.Status() == SoundStatus::STOPPED);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);
	EXPECT_EQ(FakeVoice::live.load(), 1);

	EXPECT_FALSE(player.Advance());
	check_nothing_is_open();
}

static void test_a_stop_during_the_open_reads_nothing()
{
	Player player({.frames = 3000});
	int reads = 0;
	player.host.file.on_read = [&] { reads++; };
	player.host.on_open = [&] { player.sound.Stop(); };

	player.Play(-1800.0);
	EXPECT_FALSE(player.Advance());

	EXPECT_EQ(reads, 0);
	EXPECT_FALSE(player.voice->running);
	EXPECT_TRUE(player.host.failures.empty());
	check_nothing_is_open();
}

static void test_playing_again_during_the_silence_starts_it_over()
{
	Player player({.frames = 3000});
	player.PlayLoaded(-1800.0);
	player.Hear(500);

	const std::shared_ptr<StreamSession> first = player.session;
	const std::shared_ptr<VoiceControl> first_voice = player.voice;
	player.PlayLoaded(-300.0);

	EXPECT_FALSE(first_voice->running);
	EXPECT_FALSE(first->Advance(player.host.Host()));

	EXPECT_EQ(player.sound.PositionMs(), -300.0);
	player.Hear(400);
	EXPECT_TRUE(player.voice->heard == join({silent_frames(300), frame_range(0, 100)}));
}

static void test_a_loop_does_not_repeat_the_silence()
{
	Player player({.frames = 300}, true);

	player.PlayLoaded(-400.0);
	player.Hear(1000);

	EXPECT_TRUE(player.voice->heard == join({silent_frames(400), frame_range(0, 300), frame_range(0, 300)}));
	EXPECT_EQ(player.sound.PositionMs(), 600.0);
}

static void test_a_short_sound_finishes_after_its_last_frame()
{
	for (const uint32_t frames : {0u, 100u}) {
		Player player({.frames = frames});
		player.PlayLoaded(-400.0);

		// The whole sound is queued behind the silence.
		player.voice->Play(399);
		EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);

		player.voice->Play(1 + frames);
		EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
		EXPECT_EQ(player.sound.PositionMs(), static_cast<double>(frames));
		EXPECT_FALSE(player.Advance());
	}
}

static void test_the_silence_is_limited()
{
	constexpr size_t longest_silence = 30'000;

	Player longest({.frames = 3000});
	longest.PlayLoaded(-max_silence_ms);
	EXPECT_TRUE(longest.host.silences_cut.empty());
	EXPECT_EQ(longest.voice->queue.size(), 30 + stream_buffer_count);

	for (const double start_ms : {-30'000.5, -45'000.0, -infinity}) {
		Player player({.frames = 3000});

		player.Play(start_ms);
		EXPECT_EQ(player.sound.PositionMs(), -max_silence_ms);

		player.Advance();
		EXPECT_EQ(player.sound.PositionMs(), -max_silence_ms);
		EXPECT_TRUE(player.host.silences_cut == std::vector<double>{start_ms});

		player.Hear(longest_silence + 100);
		EXPECT_EQ(player.sound.PositionMs(), 100.0);
		EXPECT_TRUE(player.voice->heard == join({silent_frames(longest_silence), frame_range(0, 100)}));
	}
}

static void test_silence_in_8_bit_is_the_middle_of_its_range()
{
	constexpr uint32_t four_silent_channels = 0x80808080;
	FakeFile file = {.frames = 3000};
	file.format.channels = 4;
	file.format.bits_per_sample = 8;
	Player player(file);

	player.PlayLoaded(-1500.0);
	player.Hear(1600);

	EXPECT_TRUE(player.voice->heard == join({silent_frames(1500, four_silent_channels), frame_range(0, 100)}));
}

static size_t silent_bytes(const SilentStart &silence, const uint8_t **samples)
{
	size_t total = 0;

	silence.Submit([&](const uint8_t *chunk, const size_t bytes) {
		*samples = chunk;
		total += bytes;
	});

	return total;
}

static void test_a_restart_changes_the_length_and_not_the_samples()
{
	const SoundStreamFormat format = {.sample_rate = 1000, .channels = 2, .bits_per_sample = 16, .is_float = false};
	const uint8_t *before = nullptr;
	const uint8_t *after = nullptr;
	SilentStart silence(-100.0, format);

	EXPECT_EQ(silent_bytes(silence, &before), size_t{100 * 4});

	silence.Restart(-2500.0);
	EXPECT_EQ(silence.Frames(), uint64_t{2500});
	EXPECT_EQ(silent_bytes(silence, &after), size_t{2500 * 4});
	EXPECT_TRUE(before == after);
}

// Plays the buffer as XAudio2 does: its play region, and then all of it once for each loop.
static uint64_t frames_heard(const LoopedSilence &looped, const SoundStreamFormat &format)
{
	const uint64_t buffer_frames = looped.bytes / format.BytesPerFrame();

	EXPECT_TRUE(looped.play_frames > 0);
	EXPECT_EQ(looped.play_begin + looped.play_frames, buffer_frames);

	return looped.play_frames + looped.loop_count * buffer_frames;
}

static void test_a_looped_silence_has_every_frame()
{
	constexpr uint32_t longest_loop_count = 29;

	for (const uint32_t rate : {8000u, 22050u, 44100u, 48000u}) {
		const SoundStreamFormat format = {.sample_rate = rate, .channels = 2, .bits_per_sample = 16, .is_float = false};
		SilentStart silence(-1.0, format);

		for (const double start_ms : {-0.2, -1.0, -999.9, -1000.0, -1000.2, -1234.567, -2000.0, -29'999.9, -max_silence_ms}) {
			silence.Restart(start_ms);

			const LoopedSilence looped = silence.Looped();
			EXPECT_EQ(frames_heard(looped, format), static_cast<uint64_t>(-start_ms * rate / 1000.0));
			EXPECT_TRUE(looped.loop_count <= longest_loop_count);
		}
	}
}

static void test_a_start_that_is_not_below_zero_has_no_silence()
{
	for (const double start_ms : {-0.0, std::numeric_limits<double>::quiet_NaN(), infinity}) {
		Player player({.frames = 3000});

		player.Play(start_ms);
		EXPECT_EQ(player.sound.PositionMs(), 0.0);

		player.Advance();
		EXPECT_EQ(player.sound.PositionMs(), 0.0);
		EXPECT_EQ(player.host.starts_outside.size(), start_ms == 0.0 ? size_t{0} : size_t{1});

		player.Hear(100);
		EXPECT_TRUE(player.voice->heard == frame_range(0, 100));
	}
}

int main()
{
	test_the_clock_runs_through_zero_into_the_sound();
	test_a_start_between_two_frames_rounds_the_silence_down();
	test_the_first_frame_of_the_sound_is_at_exactly_zero();
	test_the_silence_plays_before_the_file_is_opened();
	test_an_open_that_ends_during_the_silence_delays_nothing();
	test_an_open_slower_than_the_silence_waits_at_zero();
	test_a_failure_during_the_silence_stops_it();
	test_a_file_with_another_format_fails();
	test_a_voice_that_does_not_start_holds_the_start();
	test_a_stop_during_the_silence_releases_everything();
	test_a_stop_during_the_open_reads_nothing();
	test_playing_again_during_the_silence_starts_it_over();
	test_a_loop_does_not_repeat_the_silence();
	test_a_short_sound_finishes_after_its_last_frame();
	test_the_silence_is_limited();
	test_silence_in_8_bit_is_the_middle_of_its_range();
	test_a_restart_changes_the_length_and_not_the_samples();
	test_a_looped_silence_has_every_frame();
	test_a_start_that_is_not_below_zero_has_no_silence();

	return 0;
}
