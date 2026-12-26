#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include "Core/Sound/SoundStream.h"

namespace xxmi::core {

// The frames one play sends to its voice, in order:
// from its start offset to the end, and then over and over if it loops.
// Throws whatever the stream throws.
class PlayReader {
public:
	PlayReader(std::unique_ptr<SoundStream> stream, double start_ms, bool loop);

	// Does a short piece of the reading the constructor needs for this start, and returns false while some is left.
	[[nodiscard]] static bool PrepareStart(SoundStream &stream, double start_ms);

	[[nodiscard]] const SoundStreamFormat &Format() const;

	// 0 if the offset asked for lies outside the sound.
	[[nodiscard]] double StartMs() const;

	// Returns fewer frames than asked only at the end of a sound that does not loop.
	// A loop with no frames in it ends too, since it would never fill anything.
	size_t Read(uint8_t *buffer, size_t frames);

private:
	std::unique_ptr<SoundStream> stream;
	bool loop;
	double start_ms = 0.0;

	// What a pass after the first repeats, whose end is empty for the end of the sound.
	uint64_t loop_begin = 0;
	std::optional<uint64_t> loop_end;

	uint64_t position = 0;
	uint64_t pass_begin = 0;

	uint32_t SeekToStart(double wanted_ms);
	void FindLoopRegion(uint32_t play_begin);
	size_t ReadPass(uint8_t *buffer, size_t frames);
	bool StartNextPass();
	void RewindTo(uint64_t frame);
};

}
