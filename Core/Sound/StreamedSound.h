#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include "Core/Sound/SoundStatus.h"
#include "Core/Sound/SoundStream.h"
#include "Core/Sound/StreamSession.h"

namespace xxmi::core {

// The length of a streamed sound in frames, or 0 until it is known.
using StreamLength = std::atomic<uint64_t>;

// Asks the worker for a length the header of the file did not give.
struct StreamCount {
	std::wstring sound_name;
	std::wstring path;
	std::weak_ptr<StreamLength> length; // Expires with the sound, whose length nobody asks for then
};

// A sound section that streams its file, and the play it started last.
// The caller serialises the calls.
class StreamedSound {
public:
	// Keeps what the header of the opened file says, and not the file.
	StreamedSound(std::wstring name, std::wstring path, bool loop, const SoundStream &opened);
	~StreamedSound();

	StreamedSound(const StreamedSound &) = delete;
	StreamedSound &operator=(const StreamedSound &) = delete;

	// Cancels the last play. The new one is silent until a worker gets it.
	std::shared_ptr<StreamSession> Play(double start_ms, CreateSoundVoice create_voice);
	void Stop();

	// Of the last play. The next one starts with both at 1.
	void SetVolume(float volume);
	void SetSpeed(float speed);

	[[nodiscard]] SoundStatus Status() const;
	[[nodiscard]] double PositionMs() const;

	// In whole milliseconds, as the length of a sound in memory is, and 0 until it is known.
	[[nodiscard]] double LengthMs() const;

	[[nodiscard]] bool LengthKnown() const;
	[[nodiscard]] StreamCount CountRequest() const;

private:
	std::wstring name;
	std::wstring path;
	bool loop;
	SoundStreamFormat format;
	std::shared_ptr<StreamLength> length;
	std::shared_ptr<Mp3SeekTable> seek_table; // Only the worker uses it
	std::shared_ptr<StreamSession> session;

	[[nodiscard]] double LoadingPositionMs(double start_ms) const;
};

}
