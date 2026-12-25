#include "Core/Sound/SilentStart.h"
#include <algorithm>

namespace xxmi::core {

namespace {

uint8_t silent_byte(const SoundStreamFormat &format)
{
	constexpr uint8_t unsigned_8_bit_middle = 0x80;
	return format.bits_per_sample == 8 ? unsigned_8_bit_middle : 0;
}

}

SilentStart::SilentStart(const double start_ms, const SoundStreamFormat &format) :
	frames(static_cast<uint64_t>(-start_ms * format.sample_rate / 1000.0)),
	bytes(static_cast<size_t>(frames) * format.BytesPerFrame())
{
	const size_t second_bytes = static_cast<size_t>(format.sample_rate) * format.BytesPerFrame();
	chunk.assign(std::min(bytes, second_bytes), silent_byte(format));
}

uint64_t SilentStart::Frames() const
{
	return frames;
}

void SilentStart::SubmitTo(SoundVoice &voice) const
{
	for (size_t left = bytes; left;) {
		const size_t count = std::min(left, chunk.size());

		voice.Submit(chunk.data(), count);
		left -= count;
	}
}

double silent_start_position_ms(const double start_ms, const uint64_t samples_played, const uint64_t silence_frames, const uint32_t rate)
{
	const double frames_from_sound = static_cast<double>(samples_played) - static_cast<double>(silence_frames);

	// The rounding of a double can put the first frame a hair before the start.
	return std::max(start_ms, frames_from_sound * 1000.0 / rate);
}

}
