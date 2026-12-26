#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>
#include "Core/Sound/PlayReader.h"
#include "Core/Sound/SilentStart.h"
#include "Core/Sound/SoundStatus.h"
#include "Core/Sound/SoundStream.h"
#include "Core/Sound/SoundVoice.h"

namespace xxmi::core {

constexpr size_t stream_buffer_count = 4;
constexpr uint32_t stream_buffer_ms = 250;

// Throws a std::exception whose text says why.
using CreateSoundVoice = std::function<std::unique_ptr<SoundVoice>(const SoundStreamFormat &format)>;

// What streaming needs from outside, called on the worker thread with no lock held.
struct StreamHost {
	// Throws a std::exception whose text says why, as OpenSoundStream does.
	std::function<std::unique_ptr<SoundStream>(const std::wstring &path)> open;
	std::function<void(const std::wstring &sound_name, const std::wstring &path, const char *reason)> report_failure;
	std::function<void(const std::wstring &sound_name, double start_ms)> report_start_outside;
	std::function<void(const std::wstring &sound_name, double start_ms)> report_silence_cut;
};

struct StreamPlay {
	std::wstring sound_name;
	std::wstring path;
	SoundStreamFormat format; // As the file had it when the section was loaded
	double start_ms;
	double loading_position_ms; // start_ms cut to -max_silence_ms, or 0 if it is known to lie outside the sound
	bool loop;
	CreateSoundVoice create_voice;
	std::shared_ptr<Mp3SeekTable> seek_table; // Shared by all plays of the sound
};

// One play of a streamed sound, which owns the file, the buffers and the voice.
// A negative start plays that much silence first, which begins before the file is opened.
// The worker opens, feeds and releases them.
// The other threads only ask and cancel, which waits for neither the disk nor the audio thread.
class StreamSession {
public:
	explicit StreamSession(StreamPlay play);

	// Silences the play at once, and leaves the release to the worker.
	void Cancel();

	// From the start, if the voice has not started yet.
	void SetVolume(float volume);
	void SetSpeed(float speed);

	[[nodiscard]] SoundStatus Status() const;

	// Never decreases until the play is cancelled, which makes it 0, and stands still once it has failed.
	// The one exception is a start offset that turns out to lie outside the sound once the file is read.
	[[nodiscard]] double PositionMs() const;

	// Worker only. Opens the file on the first call, and refills the voice on every one.
	// A start far into an MP3 may take several calls, and the play is LOADING until the last of them.
	// False once the play is over and all it owned is released.
	bool Advance(const StreamHost &host);

private:
	StreamPlay play;

	// Only the worker uses these.
	std::optional<SilentStart> silence;
	std::unique_ptr<SoundStream> opened; // Until the reader takes it
	std::optional<PlayReader> reader;
	std::array<std::vector<uint8_t>, stream_buffer_count> buffers;
	size_t buffer_frames = 0;
	size_t next_buffer = 0;
	uint64_t submitted_buffers = 0; // Without those of the silence

	// Guards the rest, for a few instructions and voice calls at a time.
	// Only the worker changes the voice pointer and all_submitted, so it reads them without the lock.
	mutable std::mutex mutex;
	std::unique_ptr<SoundVoice> voice;
	float volume = 1.0f;
	float speed = 1.0f;
	SoundStatus status = SoundStatus::LOADING;
	bool all_submitted = false;
	double begin_ms;
	uint32_t sample_rate = 0; // 0 until the voice starts
	uint64_t silence_frames = 0;
	mutable uint64_t samples_played = 0;

	[[nodiscard]] bool Active() const;
	[[nodiscard]] SoundStatus LockedStatus() const;
	void UpdateSamplesPlayed() const;

	void Load(const StreamHost &host);
	[[nodiscard]] std::unique_ptr<SoundStream> OpenFile(const StreamHost &host) const;
	void LoadBehindSilence(const StreamHost &host);
	void StartSilence(const StreamHost &host);
	void AllocateBuffers();
	void StartVoice(std::unique_ptr<SoundVoice> loaded_voice, double start_ms, uint32_t rate);
	[[nodiscard]] bool WantsBuffer() const;
	void Refill();
	void SubmitNextBuffer(SoundVoice &target);
	bool Fail();
	void Release();
};

}
