#pragma once

#include <cmath>

namespace xxmi::core {

// DirectXTK asks for the speed as a shift in octaves,
// which is the same resampling the other way around:
inline float speed_to_octaves(const float speed)
{
	return speed == 1.0f ? 0.0f : std::log2(speed);
}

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
