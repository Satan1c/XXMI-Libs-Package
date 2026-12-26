#pragma once

// A voice that keeps the frames it played, and the clock a test moves it with.

#include "Core/Sound/SoundVoice.h"
#include "Core/Sound/StreamSession.h"
#include "Core/Text.h"
#include "tests/support/FakeStream.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

constexpr size_t fake_buffer_frames = fake_rate * xxmi::core::stream_buffer_ms / 1000;

// What a test sees of a voice, and how it moves its clock. Outlives the voice.
struct VoiceControl {
	mutable std::mutex mutex;
	Frames heard;
	uint32_t frames_per_query = 0; // Lets a threaded test play without a clock of its own
	bool refuse_start = false;
	bool running = false;
	float volume = 1.0f;
	float speed = 1.0f;

	struct Queued {
		const uint8_t *samples;
		size_t frames;
	};

	std::deque<Queued> queue;
	size_t played_of_first = 0;

	// Reads the samples only now, as XAudio2 does, so memory freed too early shows up.
	// Returns the frames there were to play.
	size_t Play(const size_t frames)
	{
		const std::lock_guard held(mutex);
		return LockedPlay(frames);
	}

	size_t LockedPlay(const size_t frames)
	{
		size_t done = 0;

		while (running && done < frames && !queue.empty()) {
			const Queued &first = queue.front();
			const size_t count = std::min(frames - done, first.frames - played_of_first);
			const size_t heard_before = heard.size();

			heard.resize(heard_before + count);
			std::memcpy(heard.data() + heard_before, first.samples + played_of_first * sizeof(uint32_t), count * sizeof(uint32_t));

			played_of_first += count;
			done += count;

			if (played_of_first == first.frames) {
				queue.pop_front();
				played_of_first = 0;
			}
		}

		return done;
	}
};

class FakeVoice final : public xxmi::core::SoundVoice {
public:
	static inline std::atomic<int> live = 0;

	explicit FakeVoice(std::shared_ptr<VoiceControl> control) : control(std::move(control))
	{
		live++;
	}

	~FakeVoice() override
	{
		live--;
	}

	void Submit(const uint8_t *samples, const size_t bytes) override
	{
		const std::lock_guard held(control->mutex);
		control->queue.push_back({.samples = samples, .frames = bytes / sizeof(uint32_t)});
	}

	void Start() override
	{
		const std::lock_guard held(control->mutex);

		if (control->refuse_start)
			throw std::runtime_error("the voice does not start");

		control->running = true;
	}

	void Stop() override
	{
		const std::lock_guard held(control->mutex);
		control->running = false;
	}

	void SetVolume(const float volume) override
	{
		const std::lock_guard held(control->mutex);
		control->volume = volume;
	}

	void SetSpeed(const float speed) override
	{
		const std::lock_guard held(control->mutex);
		control->speed = speed;
	}

	[[nodiscard]] uint32_t QueuedBuffers() const override
	{
		const std::lock_guard held(control->mutex);

		control->LockedPlay(control->frames_per_query);
		return static_cast<uint32_t>(control->queue.size());
	}

	[[nodiscard]] uint64_t SamplesPlayed() const override
	{
		const std::lock_guard held(control->mutex);

		control->LockedPlay(control->frames_per_query);
		return control->heard.size();
	}

private:
	std::shared_ptr<VoiceControl> control;
};

inline xxmi::core::CreateSoundVoice make_fake_voice(const std::shared_ptr<VoiceControl> &control)
{
	return [control](const xxmi::core::SoundStreamFormat &) { return std::make_unique<FakeVoice>(control); };
}

// Every path opens `file`.
struct FakeHost {
	FakeFile file;
	std::atomic<int> opens = 0;
	std::vector<std::string> failures = {};
	std::vector<double> starts_outside = {};
	std::vector<double> silences_cut = {};
	std::function<void()> on_open = {}; // Runs in every open, as long as a slow disk would take
	std::function<void()> on_failure = {}; // Runs in every failure report, as long as a slow log would take

	[[nodiscard]] xxmi::core::StreamHost Host()
	{
		return {
			.open = [this](const std::wstring &) {
				opens++;

				if (on_open)
					on_open();

				return std::make_unique<FakeStream>(file);
			},
			.report_failure = [this](const std::wstring &name, const std::wstring &, const char *reason) {
				failures.push_back(xxmi::narrow_low_bytes(name) + ": " + reason);

				if (on_failure)
					on_failure();
			},
			.report_start_outside = [this](const std::wstring &, const double start_ms) {
				starts_outside.push_back(start_ms);
			},
			.report_silence_cut = [this](const std::wstring &, const double start_ms) {
				silences_cut.push_back(start_ms);
			},
		};
	}
};
