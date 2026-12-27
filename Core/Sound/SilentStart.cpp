#include "Core/Sound/SilentStart.h"
#include <algorithm>
#include <cassert>

namespace xxmi::core {

namespace {

uint8_t silent_byte(const SoundStreamFormat &format)
{
	constexpr uint8_t unsigned_8_bit_middle = 0x80;
	return format.bits_per_sample == 8 ? unsigned_8_bit_middle : 0;
}

}

SilentStart::SilentStart(const double start_ms, const SoundStreamFormat &format) :
	format(format),
	chunk(static_cast<size_t>(format.sample_rate) * format.BytesPerFrame(), silent_byte(format))
{
	Restart(start_ms);
}

void SilentStart::Restart(const double start_ms)
{
	frames = static_cast<uint64_t>(-start_ms * format.sample_rate / 1000.0);
}

uint64_t SilentStart::Frames() const
{
	return frames;
}

void SilentStart::Submit(const std::function<void(const uint8_t *samples, size_t bytes)> &submit) const
{
	for (size_t left = static_cast<size_t>(frames) * format.BytesPerFrame(); left;) {
		const size_t count = std::min(left, chunk.size());

		submit(chunk.data(), count);
		left -= count;
	}
}

LoopedSilence SilentStart::Looped() const
{
	assert(frames > 0);

	const uint64_t chunk_frames = format.sample_rate;
	const uint64_t loop_count = (frames - 1) / chunk_frames;
	const uint64_t play_frames = frames - loop_count * chunk_frames;

	return {
		.samples = chunk.data(),
		.bytes = chunk.size(),
		.play_begin = static_cast<uint32_t>(chunk_frames - play_frames),
		.play_frames = static_cast<uint32_t>(play_frames),
		.loop_count = static_cast<uint32_t>(loop_count),
	};
}

double silent_start_position_ms(const double start_ms, const uint64_t samples_played, const uint64_t silence_frames, const uint32_t rate)
{
	const double frames_from_sound = static_cast<double>(samples_played) - static_cast<double>(silence_frames);

	// The rounding of a double can put the first frame a hair before the start.
	return std::max(start_ms, frames_from_sound * 1000.0 / rate);
}

}
