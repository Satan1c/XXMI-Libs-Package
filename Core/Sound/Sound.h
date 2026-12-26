#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <string>
#include <vector>

namespace xxmi::core {

// The loop fields of an XAUDIO2_BUFFER, in samples.
// A length of 0 with a begin of 0 means the whole sound.
struct LoopRegion {
	uint32_t begin;
	uint32_t length;
};

// What of a wav's own loop region a play can pass on:
// XAudio2 refuses the whole buffer for a region on a play that does not loop,
// one that ends past the data, or one that ends at or before the first sample played.
inline LoopRegion usable_loop_region(const LoopRegion file_region, const bool loop, const uint32_t play_begin, const size_t samples)
{
	const uint64_t end = static_cast<uint64_t>(file_region.begin) + file_region.length;

	if (!loop || !file_region.length || end > samples || play_begin >= end)
		return {.begin = 0, .length = 0};

	return file_region;
}

}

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

namespace xxmi::core {

// DirectXTK asks for the speed as a shift in octaves,
// which is the same resampling the other way around:
inline float speed_to_octaves(const float speed)
{
	return speed == 1.0f ? 0.0f : std::log2(speed);
}

struct SoundRange {
	float low;
	float high;
};

// How far either way a sound can be sped up or slowed down.
// XAudio2 builds its voices with a maximum frequency ratio of two,
// and DirectXTK holds a one shot's pitch shift to an octave,
// so both paths stop at the same place.
constexpr SoundRange sound_speed_range = {.low = 0.5f, .high = 2.0f};

// Volume is a multiplier, and this is as loud as XAudio2 will take:
constexpr SoundRange sound_volume_range = {.low = 0.0f, .high = 16777216.0f};

enum class SoundClamp {
	IN_RANGE,
	NOT_A_NUMBER, // value is the default
	CLAMPED,
};

struct ClampedSoundValue {
	float value;
	SoundClamp clamp;
};

// A value the audio engine would reject is clamped, and the caller says so:
// a sound at a speed nobody asked for is hard to explain.
inline ClampedSoundValue clamp_sound_value(const float value, const float def, const float low, const float high)
{
	if (std::isnan(value))
		return {.value = def, .clamp = SoundClamp::NOT_A_NUMBER};

	if (value < low)
		return {.value = low, .clamp = SoundClamp::CLAMPED};

	if (value > high)
		return {.value = high, .clamp = SoundClamp::CLAMPED};

	return {.value = value, .clamp = SoundClamp::IN_RANGE};
}

}

namespace xxmi::core {

// Why a wav that DirectXTK refused will not load, in words a mod author can act on.
// `head` is the front of the file, which is as much as its headers need.
std::wstring DescribeWavProblem(const std::vector<uint8_t> &head);

}

namespace xxmi::core {

// What turns a sound file into samples.
enum class SoundDecoder {
	WAV,
	MP3,
	MEDIA_FOUNDATION,
};

// Chosen by the extension, in any case.
// An unknown one is taken for a wav, whose loader says what is wrong with the file.
SoundDecoder SoundDecoderFor(const std::wstring &path);

// Whether `added` more bytes keep a buffer that holds `held` within `limit`.
inline bool fits_sound_buffer(const size_t held, const size_t added, const size_t limit)
{
	return held <= limit && added <= limit - held;
}

// Whether decoded bytes make up whole samples of every channel, and at least one.
// XAudio2 refuses a buffer that ends inside one.
inline bool holds_whole_samples(const size_t bytes, const size_t block_align)
{
	return bytes && block_align && bytes % block_align == 0;
}

}
