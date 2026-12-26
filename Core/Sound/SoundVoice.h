#pragma once

#include <cstddef>
#include <cstdint>

namespace xxmi::core {

// A voice made for one streamed play, which plays the buffers it is given in order.
// The methods can be called from several threads at once, and none of them waits for the audio thread.
// The destructor may, and no other call may be running then.
class SoundVoice {
public:
	virtual ~SoundVoice() = default;

	// The samples are not copied: they must stay as they are until QueuedBuffers no longer counts them,
	// or the voice is destroyed.
	// Throws a std::exception whose text says why.
	virtual void Submit(const uint8_t *samples, size_t bytes) = 0;

	// Throws a std::exception whose text says why.
	virtual void Start() = 0;

	// Silences the voice and keeps its buffers.
	virtual void Stop() = 0;

	// Multipliers on the sound's own level and rate, which a started voice takes up at once.
	virtual void SetVolume(float volume) = 0;
	virtual void SetSpeed(float speed) = 0;

	// Counts the buffer being played.
	[[nodiscard]] virtual uint32_t QueuedBuffers() const = 0;

	// Frames played since the voice was made, which stands still while there is nothing to play.
	[[nodiscard]] virtual uint64_t SamplesPlayed() const = 0;
};

}
