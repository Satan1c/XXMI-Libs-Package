#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>
#include "Core/Sound/SoundStream.h"

namespace xxmi::core {

// XAudio2 takes at most 64 queued buffers per voice:
// at one a second this uses 30 of them, which leaves room for the sound.
constexpr double max_silence_ms = 30'000.0;

// The silence that a play with a negative start hears before the sound.
// The voice reads its samples from here, so it must be destroyed first.
class SilentStart {
public:
	// start_ms is negative, and no further from 0 than max_silence_ms.
	SilentStart(double start_ms, const SoundStreamFormat &format);

	// For the next play on the same voice, which may still read the samples: they stay as they are.
	void Restart(double start_ms);

	// Rounded down, so the silence is never longer than asked.
	[[nodiscard]] uint64_t Frames() const;

	// Hands out all of it, as one chunk of up to a second over and over.
	void Submit(const std::function<void(const uint8_t *samples, size_t bytes)> &submit) const;

private:
	SoundStreamFormat format;
	uint64_t frames;
	std::vector<uint8_t> chunk;
};

// Exactly 0 at the first frame of the sound.
double silent_start_position_ms(double start_ms, uint64_t samples_played, uint64_t silence_frames, uint32_t rate);

}
