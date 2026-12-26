// The clock and the status of a streamed sound, with a fake file and a fake voice.
#include "tests/support/StreamPlayer.h"

using namespace xxmi::core;

static void test_a_play_goes_through_loading_playing_and_finished()
{
	Player player({.frames = 600});
	EXPECT_TRUE(player.sound.Status() == SoundStatus::STOPPED);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);

	player.Play();
	EXPECT_TRUE(player.sound.Status() == SoundStatus::LOADING);
	EXPECT_EQ(player.host.opens.load(), 0);

	EXPECT_TRUE(player.Advance());
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);

	// Everything is submitted, and still the sound plays until the voice is done.
	EXPECT_EQ(player.voice->Play(599), size_t{599});
	EXPECT_TRUE(player.Advance());
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(player.sound.PositionMs(), 599.0);

	player.voice->Play(1);
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
	EXPECT_EQ(player.sound.PositionMs(), 600.0);

	EXPECT_FALSE(player.Advance());
	check_nothing_is_open();
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
	EXPECT_EQ(player.sound.PositionMs(), 600.0);
	EXPECT_TRUE(player.voice->heard == frame_range(0, 600));

	player.sound.Stop();
	EXPECT_TRUE(player.sound.Status() == SoundStatus::STOPPED);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);
}

static void test_the_position_starts_at_the_offset()
{
	Player player({.frames = 3000});

	player.Play(1200.5);
	EXPECT_EQ(player.sound.PositionMs(), 1200.5);

	player.Advance();
	EXPECT_EQ(player.sound.PositionMs(), 1200.5);

	player.Hear(300);
	EXPECT_EQ(player.sound.PositionMs(), 1500.5);
	EXPECT_TRUE(player.voice->heard == frame_range(1200, 1500));
	EXPECT_TRUE(player.host.starts_outside.empty());
}

static void test_a_start_outside_plays_from_the_start()
{
	Player player({.frames = 100});

	player.Play(100.0);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);

	player.Advance();
	player.Hear(10);
	EXPECT_EQ(player.sound.PositionMs(), 10.0);
	EXPECT_TRUE(player.voice->heard == frame_range(0, 10));
	EXPECT_TRUE(player.host.starts_outside == std::vector<double>{100.0});
	EXPECT_TRUE(player.host.failures.empty());
}

static void test_buffers_are_refilled_without_a_missing_frame()
{
	Player player({.frames = 5000});
	player.PlayLoaded();
	EXPECT_EQ(player.voice->queue.size(), stream_buffer_count);
	EXPECT_EQ(player.voice->queue.front().frames, fake_buffer_frames);

	player.Hear(5000);
	EXPECT_TRUE(player.voice->heard == frame_range(0, 5000));
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
}

static void test_a_sound_of_whole_buffers_finishes()
{
	Player player({.frames = 2 * fake_buffer_frames});

	player.PlayLoaded();
	player.Hear(2 * fake_buffer_frames);

	EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
	EXPECT_EQ(player.sound.PositionMs(), 2.0 * stream_buffer_ms);
}

static void test_a_loop_goes_on_and_counts_on()
{
	Player player({.frames = 300}, true);

	player.PlayLoaded(100.0);
	player.Hear(800);

	EXPECT_TRUE(player.voice->heard == join({frame_range(100, 300), frame_range(0, 300), frame_range(0, 300)}));
	EXPECT_EQ(player.sound.PositionMs(), 900.0);
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);
}

static void test_a_stall_pauses_the_clock()
{
	Player player({.frames = 5000});
	constexpr size_t buffered = stream_buffer_count * fake_buffer_frames;
	player.PlayLoaded();

	// The worker is late, so the voice runs dry.
	EXPECT_EQ(player.voice->Play(2 * buffered), buffered);
	EXPECT_EQ(player.sound.PositionMs(), static_cast<double>(buffered));
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);

	EXPECT_TRUE(player.Advance());
	EXPECT_EQ(player.sound.PositionMs(), static_cast<double>(buffered));

	player.Hear(100);
	EXPECT_TRUE(player.voice->heard == frame_range(0, buffered + 100));
}

static void test_a_stop_silences_at_once_and_releases_later()
{
	Player player({.frames = 5000});
	player.PlayLoaded();
	player.Hear(100);

	player.sound.Stop();
	EXPECT_EQ(player.voice->Play(10), size_t{0});
	EXPECT_TRUE(player.sound.Status() == SoundStatus::STOPPED);
	EXPECT_EQ(player.sound.PositionMs(), 0.0);
	EXPECT_EQ(FakeVoice::live.load(), 1);

	EXPECT_FALSE(player.Advance());
	check_nothing_is_open();
}

static void test_a_stop_before_loading_opens_nothing()
{
	Player player({.frames = 5000});

	player.Play();
	player.sound.Stop();

	EXPECT_FALSE(player.Advance());
	EXPECT_EQ(player.host.opens.load(), 0);
}

static void test_a_stop_while_loading_starts_no_voice()
{
	FakeFile file = {.frames = 5000};
	Player player(file);
	int reads = 0;

	player.host.file.on_read = [&] {
		reads++;
		player.sound.Stop();
	};

	player.Play();
	EXPECT_FALSE(player.Advance());

	EXPECT_EQ(reads, 1);
	EXPECT_FALSE(player.voice->running);
	EXPECT_TRUE(player.host.failures.empty());
	check_nothing_is_open();
}

static void test_a_play_loads_until_its_start_is_scanned()
{
	Player player({.frames = 3000, .scan_steps = 2});
	player.Play(1200.0);

	for (int step = 0; step < 2; step++) {
		EXPECT_TRUE(player.Advance());
		EXPECT_TRUE(player.sound.Status() == SoundStatus::LOADING);
		EXPECT_EQ(player.sound.PositionMs(), 1200.0);
	}

	EXPECT_TRUE(player.Advance());
	EXPECT_TRUE(player.sound.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(player.host.opens.load(), 1);

	player.Hear(300);
	EXPECT_TRUE(player.voice->heard == frame_range(1200, 1500));
}

static void test_a_stop_while_scanning_lets_the_file_go()
{
	Player player({.frames = 3000, .scan_steps = 2});
	player.Play(1200.0);
	EXPECT_TRUE(player.Advance());

	player.sound.Stop();
	EXPECT_FALSE(player.Advance());
	EXPECT_FALSE(player.voice->running);
	check_nothing_is_open();
}

static void test_playing_again_restarts()
{
	Player player({.frames = 5000});
	player.PlayLoaded();
	player.Hear(400);

	const std::shared_ptr<StreamSession> first = player.session;
	const std::shared_ptr<VoiceControl> first_voice = player.voice;
	player.PlayLoaded(50.0);

	EXPECT_FALSE(first_voice->running);
	EXPECT_TRUE(first->Status() == SoundStatus::STOPPED);
	EXPECT_FALSE(first->Advance(player.host.Host()));

	EXPECT_EQ(player.sound.PositionMs(), 50.0);
	player.Hear(10);
	EXPECT_TRUE(player.voice->heard == frame_range(50, 60));
}

static void test_a_failing_read_names_the_sound_and_holds_the_clock()
{
	Player player({.frames = 5000, .failing_frame = 1100});
	player.PlayLoaded();

	player.voice->Play(300);
	EXPECT_FALSE(player.Advance());

	EXPECT_TRUE(player.sound.Status() == SoundStatus::FAILED);
	EXPECT_EQ(player.sound.PositionMs(), 300.0);
	EXPECT_TRUE(player.host.failures == std::vector<std::string>{"SoundTest: the disk is gone"});
	check_nothing_is_open();
}

static void check_nothing_moves_while_the_failure_is_logged(Player &player, const double failed_at_ms)
{
	player.host.on_failure = [&player, failed_at_ms] {
		EXPECT_TRUE(player.sound.Status() == SoundStatus::FAILED);
		EXPECT_EQ(player.sound.PositionMs(), failed_at_ms);

		EXPECT_EQ(player.voice->Play(350), size_t{0});
		EXPECT_EQ(player.sound.PositionMs(), failed_at_ms);

		// XAudio2 may still count the pass it was in when the voice was stopped.
		player.voice->heard.resize(player.voice->heard.size() + 10);
		EXPECT_EQ(player.sound.PositionMs(), failed_at_ms);
	};

	EXPECT_FALSE(player.Advance());

	EXPECT_EQ(player.host.failures.size(), size_t{1});
	EXPECT_TRUE(player.sound.Status() == SoundStatus::FAILED);
	EXPECT_EQ(player.sound.PositionMs(), failed_at_ms);
	check_nothing_is_open();
}

static void test_a_failure_stops_the_clock_before_it_is_logged()
{
	Player missing({.frames = 3000});
	missing.host.on_open = [&] {
		missing.voice->Play(600);
		EXPECT_EQ(missing.sound.PositionMs(), -1200.0);
		throw std::runtime_error("the file is gone");
	};

	missing.Play(-1800.0);
	check_nothing_moves_while_the_failure_is_logged(missing, -1200.0);

	Player unreadable({.frames = 5000, .failing_frame = 1100});
	unreadable.PlayLoaded();
	unreadable.voice->Play(300);
	EXPECT_EQ(unreadable.sound.PositionMs(), 300.0);
	check_nothing_moves_while_the_failure_is_logged(unreadable, 300.0);
}

static void test_a_stop_while_the_failure_is_logged_wins()
{
	Player player({.frames = 5000, .failing_frame = 1100});
	player.host.on_failure = [&] { player.sound.Stop(); };
	player.PlayLoaded();
	player.voice->Play(300);

	EXPECT_FALSE(player.Advance());

	EXPECT_TRUE(player.session->Status() == SoundStatus::STOPPED);
	EXPECT_EQ(player.session->PositionMs(), 0.0);
	check_nothing_is_open();
}

static void test_a_load_that_fails_never_plays()
{
	Player unreadable({.frames = 5000, .failing_frame = 0});
	unreadable.Play(20.0);

	EXPECT_FALSE(unreadable.Advance());
	EXPECT_TRUE(unreadable.sound.Status() == SoundStatus::FAILED);
	EXPECT_EQ(unreadable.sound.PositionMs(), 20.0);
	EXPECT_EQ(unreadable.host.failures.size(), size_t{1});

	Player voiceless({.frames = 5000});
	voiceless.Play();
	voiceless.voice->refuse_start = true;

	EXPECT_FALSE(voiceless.Advance());
	EXPECT_TRUE(voiceless.sound.Status() == SoundStatus::FAILED);
	EXPECT_TRUE(voiceless.host.failures == std::vector<std::string>{"SoundTest: the voice does not start"});
	check_nothing_is_open();
}

static void test_an_empty_sound_finishes()
{
	for (const bool loop : {false, true}) {
		Player player({.frames = 0}, loop);
		player.Play();

		EXPECT_FALSE(player.Advance());
		EXPECT_TRUE(player.sound.Status() == SoundStatus::FINISHED);
		EXPECT_EQ(player.sound.PositionMs(), 0.0);
		check_nothing_is_open();
	}
}

static void test_the_length_is_in_whole_milliseconds()
{
	const StreamedSound known(L"SoundTest", L"song.wav", false, FakeStream({.frames = 1234}));
	EXPECT_TRUE(known.LengthKnown());
	EXPECT_EQ(known.LengthMs(), 1234.0);

	const StreamedSound unknown(L"SoundTest", L"song.mp3", false, FakeStream({.frames = 1234, .header_gives_length = false}));
	EXPECT_FALSE(unknown.LengthKnown());
	EXPECT_EQ(unknown.LengthMs(), 0.0);
}

static void test_volume_and_speed_reach_the_voice_at_any_time()
{
	Player player({.frames = 600});

	// Before the first play there is nothing to set.
	player.sound.SetVolume(0.5f);

	player.Play();
	player.sound.SetVolume(0.25f);
	player.sound.SetSpeed(1.5f);
	player.Advance();
	EXPECT_EQ(player.voice->volume, 0.25f);
	EXPECT_EQ(player.voice->speed, 1.5f);

	player.sound.SetVolume(2.0f);
	player.sound.SetSpeed(0.5f);
	EXPECT_EQ(player.voice->volume, 2.0f);
	EXPECT_EQ(player.voice->speed, 0.5f);

	player.sound.Stop();
	player.Advance();
	player.sound.SetVolume(3.0f);
	EXPECT_EQ(player.voice->volume, 2.0f);
	check_nothing_is_open();
}

int main()
{
	test_a_play_goes_through_loading_playing_and_finished();
	test_the_position_starts_at_the_offset();
	test_a_start_outside_plays_from_the_start();
	test_buffers_are_refilled_without_a_missing_frame();
	test_a_sound_of_whole_buffers_finishes();
	test_a_loop_goes_on_and_counts_on();
	test_a_stall_pauses_the_clock();
	test_a_stop_silences_at_once_and_releases_later();
	test_a_stop_before_loading_opens_nothing();
	test_a_stop_while_loading_starts_no_voice();
	test_a_play_loads_until_its_start_is_scanned();
	test_a_stop_while_scanning_lets_the_file_go();
	test_playing_again_restarts();
	test_a_failing_read_names_the_sound_and_holds_the_clock();
	test_a_failure_stops_the_clock_before_it_is_logged();
	test_a_stop_while_the_failure_is_logged_wins();
	test_a_load_that_fails_never_plays();
	test_an_empty_sound_finishes();
	test_the_length_is_in_whole_milliseconds();
	test_volume_and_speed_reach_the_voice_at_any_time();

	return 0;
}
