// Which work the streaming thread does, in what order, and what is left when it is done.
#include "Core/Sound/StreamWorker.h"
#include "tests/support/FakeStream.h"
#include "tests/support/FakeVoice.h"
#include "tests/test_support.h"

#include <thread>

using namespace xxmi::core;

static StreamedSound make_sound(const FakeFile &file, const std::wstring &name = L"SoundTest")
{
	return StreamedSound(name, L"song.wav", false, FakeStream(file));
}

static void check_nothing_is_open()
{
	EXPECT_EQ(FakeStream::live.load(), 0);
	EXPECT_EQ(FakeVoice::live.load(), 0);
}

static void test_a_play_is_fed_and_let_go()
{
	FakeHost host = {.file = {.frames = 3000}};
	StreamWorker worker(host.Host());
	StreamedSound sound = make_sound(host.file);
	const auto voice = std::make_shared<VoiceControl>();

	EXPECT_FALSE(worker.Step());

	const std::weak_ptr<StreamSession> session = [&] {
		std::shared_ptr<StreamSession> play = sound.Play(0.0, make_fake_voice(voice));
		worker.Play(play);
		return play;
	}();

	while (worker.Step())
		voice->Play(100);

	EXPECT_TRUE(voice->heard == frame_range(0, 3000));
	EXPECT_TRUE(sound.Status() == SoundStatus::FINISHED);
	check_nothing_is_open();

	sound.Stop();
	EXPECT_TRUE(session.expired());
}

static void test_quick_cycles_leave_nothing_behind()
{
	constexpr int cycles = 100;
	FakeHost host = {.file = {.frames = 5000}};
	StreamWorker worker(host.Host());
	StreamedSound songs[] = {make_sound(host.file, L"SoundA"), make_sound(host.file, L"SoundB")};
	std::vector<std::weak_ptr<StreamSession>> sessions;

	for (int cycle = 0; cycle < cycles; cycle++) {
		StreamedSound &song = songs[cycle % 2];
		std::shared_ptr<StreamSession> play = song.Play(cycle, make_fake_voice(std::make_shared<VoiceControl>()));

		sessions.push_back(play);
		worker.Play(std::move(play));

		// The worker sees some plays start, some only once they were stopped, and some not at all.
		if (cycle % 3 == 0)
			worker.Step();

		song.Stop();
		EXPECT_TRUE(FakeStream::live.load() <= 1);
	}

	EXPECT_FALSE(worker.Step());
	check_nothing_is_open();
	EXPECT_TRUE(host.opens.load() < cycles);
	EXPECT_TRUE(host.failures.empty());

	for (const std::weak_ptr<StreamSession> &session : sessions)
		EXPECT_TRUE(session.expired());
}

static void test_a_reload_during_the_silence_leaves_nothing_behind()
{
	FakeHost host = {.file = {.frames = 3000}};
	StreamWorker worker(host.Host());
	const auto voice = std::make_shared<VoiceControl>();

	{
		StreamedSound sound = make_sound(host.file);
		worker.Play(sound.Play(-1800.0, make_fake_voice(voice)));

		EXPECT_TRUE(worker.Step());
		EXPECT_EQ(voice->Play(500), size_t{500});
	}

	// The section is gone, and with it the sound at once, but the voice waits for the worker.
	EXPECT_EQ(voice->Play(10), size_t{0});
	EXPECT_EQ(FakeVoice::live.load(), 1);

	EXPECT_FALSE(worker.Step());
	check_nothing_is_open();
	EXPECT_TRUE(host.failures.empty());
}

static void test_plays_go_before_counting()
{
	FakeHost host = {.file = {.frames = 3000, .header_gives_length = false}};
	StreamWorker worker(host.Host());
	StreamedSound first = make_sound(host.file, L"SoundA");
	StreamedSound second = make_sound(host.file, L"SoundB");
	const auto voice = std::make_shared<VoiceControl>();

	worker.CountFrames(first.CountRequest());
	worker.CountFrames(second.CountRequest());
	worker.Play(first.Play(0.0, make_fake_voice(voice)));

	// The play is loaded in the same step that counts one file.
	EXPECT_TRUE(worker.Step());
	EXPECT_TRUE(first.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(first.LengthMs(), 3000.0);
	EXPECT_EQ(second.LengthMs(), 0.0);

	EXPECT_TRUE(worker.Step());
	EXPECT_EQ(second.LengthMs(), 3000.0);
	EXPECT_TRUE(first.Status() == SoundStatus::PLAYING);

	first.Stop();
	EXPECT_FALSE(worker.Step());
	check_nothing_is_open();
}

static void test_a_play_that_arrives_during_a_load_delays_the_count()
{
	FakeHost host = {.file = {.frames = 3000, .header_gives_length = false}};
	StreamWorker worker(host.Host());
	StreamedSound first = make_sound(host.file, L"SoundA");
	StreamedSound second = make_sound(host.file, L"SoundB");
	const auto voice = std::make_shared<VoiceControl>();

	host.file.on_read = [&] {
		if (second.Status() == SoundStatus::STOPPED)
			worker.Play(second.Play(0.0, make_fake_voice(voice)));
	};

	worker.CountFrames(first.CountRequest());
	worker.Play(first.Play(0.0, make_fake_voice(std::make_shared<VoiceControl>())));

	worker.Step();
	EXPECT_EQ(first.LengthMs(), 0.0);

	worker.Step();
	EXPECT_TRUE(second.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(first.LengthMs(), 3000.0);

	first.Stop();
	second.Stop();
	EXPECT_FALSE(worker.Step());
}

static void test_a_scan_starves_no_other_play_and_goes_before_counting()
{
	FakeHost host = {.file = {.frames = 5000, .header_gives_length = false, .scan_steps = 10}};
	StreamWorker worker(host.Host());
	StreamedSound playing = make_sound(host.file, L"SoundA");
	StreamedSound scanning = make_sound(host.file, L"SoundB");
	const auto voice = std::make_shared<VoiceControl>();

	worker.Play(playing.Play(0.0, make_fake_voice(voice)));
	EXPECT_TRUE(worker.Step());

	worker.Play(scanning.Play(1000.0, make_fake_voice(std::make_shared<VoiceControl>())));
	worker.CountFrames(playing.CountRequest());

	for (int step = 0; step < 10; step++) {
		EXPECT_EQ(voice->Play(fake_buffer_frames), fake_buffer_frames);
		EXPECT_TRUE(worker.Step());
		EXPECT_EQ(voice->queue.size(), stream_buffer_count);
		EXPECT_TRUE(scanning.Status() == SoundStatus::LOADING);
		EXPECT_EQ(playing.LengthMs(), 0.0);
	}

	EXPECT_TRUE(worker.Step());
	EXPECT_TRUE(scanning.Status() == SoundStatus::PLAYING);
	EXPECT_EQ(playing.LengthMs(), 5000.0);

	playing.Stop();
	scanning.Stop();
	EXPECT_FALSE(worker.Step());
	check_nothing_is_open();
}

static void test_a_length_nobody_needs_is_not_counted()
{
	FakeHost host = {.file = {.frames = 3000, .header_gives_length = false}};
	StreamWorker worker(host.Host());

	worker.CountFrames(make_sound(host.file).CountRequest());

	EXPECT_FALSE(worker.Step());
	EXPECT_EQ(host.opens.load(), 0);
}

static void test_a_count_that_fails_names_the_sound()
{
	const StreamedSound sound = make_sound({.frames = 3000, .header_gives_length = false});
	std::vector<std::wstring> failed;
	StreamWorker worker({
		.open = [](const std::wstring &) -> std::unique_ptr<SoundStream> { throw std::runtime_error("the file is gone"); },
		.report_failure = [&failed](const std::wstring &name, const std::wstring &, const char *) { failed.push_back(name); },
		.report_start_outside = [](const std::wstring &, double) {},
		.report_silence_cut = [](const std::wstring &, double) {},
	});

	worker.CountFrames(sound.CountRequest());
	worker.Step();

	EXPECT_TRUE(failed == std::vector<std::wstring>{L"SoundTest"});
	EXPECT_EQ(sound.LengthMs(), 0.0);
}

// The worker and this thread at once, which plays, asks and stops as a frame of a game does.
// The voice plays as it is asked, so the test ends as soon as both threads have done their part.
static void test_a_game_thread_and_the_worker()
{
	constexpr int cycles = 100;
	FakeHost host = {.file = {.frames = 5000}};
	StreamWorker worker(host.Host());
	StreamedSound sound = make_sound(host.file);

	std::jthread thread([&worker](const std::stop_token &stop) { worker.Run(stop); });

	const auto play = [&](const double start_ms) {
		const auto voice = std::make_shared<VoiceControl>();
		voice->frames_per_query = 10;
		worker.Play(sound.Play(start_ms, make_fake_voice(voice)));
	};

	const auto wait_while = [&](const SoundStatus status) {
		while (sound.Status() == status)
			std::this_thread::yield();
	};

	for (int cycle = 0; cycle < cycles; cycle++) {
		const double start_ms = cycle % 3 == 0 ? -50.0 * cycle : cycle;
		play(start_ms);

		if (cycle % 4 == 0)
			wait_while(SoundStatus::LOADING);

		EXPECT_TRUE(sound.PositionMs() >= start_ms);

		if (cycle % 2 == 0)
			sound.Stop();
	}

	// The last play is heard to its end, with a clock that never goes back.
	constexpr double last_start_ms = -1800.0;
	play(last_start_ms);
	wait_while(SoundStatus::LOADING);

	for (double before = last_start_ms; sound.Status() == SoundStatus::PLAYING;) {
		const double now = sound.PositionMs();
		EXPECT_TRUE(now >= before);
		before = now;
	}

	EXPECT_TRUE(sound.Status() == SoundStatus::FINISHED);
	EXPECT_EQ(sound.PositionMs(), 5000.0);

	thread.request_stop();
	thread.join();

	// The thread may have been stopped before it let the last play go.
	EXPECT_FALSE(worker.Step());
	check_nothing_is_open();
	EXPECT_TRUE(host.failures.empty());
}

int main()
{
	test_a_play_is_fed_and_let_go();
	test_quick_cycles_leave_nothing_behind();
	test_a_reload_during_the_silence_leaves_nothing_behind();
	test_plays_go_before_counting();
	test_a_play_that_arrives_during_a_load_delays_the_count();
	test_a_scan_starves_no_other_play_and_goes_before_counting();
	test_a_length_nobody_needs_is_not_counted();
	test_a_count_that_fails_names_the_sound();
	test_a_game_thread_and_the_worker();

	return 0;
}
