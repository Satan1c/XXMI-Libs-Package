#pragma once

#include "Core/Sound/StreamedSound.h"
#include "tests/support/FakeStream.h"
#include "tests/support/FakeVoice.h"
#include "tests/test_support.h"

#include <algorithm>
#include <memory>

// A sound section and the worker's part of its last play, one step at a time.
class Player {
public:
	FakeHost host;
	std::shared_ptr<VoiceControl> voice = std::make_shared<VoiceControl>();
	xxmi::core::StreamedSound sound;
	std::shared_ptr<xxmi::core::StreamSession> session;

	explicit Player(const FakeFile &file, const bool loop = false) :
		host{.file = file},
		sound(L"SoundTest", L"song.wav", loop, FakeStream(file))
	{}

	void Play(const double start_ms = 0.0)
	{
		voice = std::make_shared<VoiceControl>();
		session = sound.Play(start_ms, make_fake_voice(voice));
	}

	bool Advance()
	{
		return session->Advance(host.Host());
	}

	void PlayLoaded(const double start_ms = 0.0)
	{
		Play(start_ms);
		Advance();
	}

	// Plays in small steps with the worker keeping up, and checks that the clock only goes forward.
	void Hear(const size_t frames)
	{
		constexpr size_t step_frames = 33;

		for (size_t done = 0; done < frames;) {
			const double before = sound.PositionMs();
			done += voice->Play(std::min(step_frames, frames - done));

			EXPECT_TRUE(sound.PositionMs() > before);
			Advance();
			EXPECT_TRUE(sound.PositionMs() > before);
		}
	}
};

inline void check_nothing_is_open()
{
	EXPECT_EQ(FakeStream::live.load(), 0);
	EXPECT_EQ(FakeVoice::live.load(), 0);
}
