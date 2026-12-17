#pragma once

#include <cstddef>
#include <cstdint>

namespace xxmi::core {

// The sample a start offset in milliseconds lands on,
// or false if it lies outside the sound: negative, not a number, or past the end.
// Worked out in double because an ini expression can give any float,
// and casting one that is out of range to an integer is undefined.
inline bool offset_to_sample(const double start_ms, const uint32_t rate, const size_t length, uint32_t *sample)
{
	const double position = start_ms * rate / 1000.0;

	if (!(position >= 0.0) || !(position < static_cast<double>(length)))
		return false;

	*sample = static_cast<uint32_t>(position);
	return true;
}

// Where a track is in its sound, from the samples its voice has played.
// samples_at_start is the voice's own counter when the track began,
// since a voice counts across stops and starts.
inline double track_position_ms(const double start_ms, const uint64_t samples_played, const uint64_t samples_at_start, const uint32_t rate)
{
	return start_ms + static_cast<double>(samples_played - samples_at_start) * 1000.0 / static_cast<double>(rate);
}

}
