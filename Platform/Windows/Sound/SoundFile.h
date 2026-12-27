#pragma once

#include <windows.h>
#include <mmreg.h>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include "Core/Sound/Sound.h"

namespace SoundEngine {

	// A sound file read whole, and decoded to PCM if it was compressed.
	// `format` and `samples` point into `buffer`,
	// because DirectX::SoundEffect takes the buffer over and keeps both pointers.
	struct DecodedSound {
		std::unique_ptr<uint8_t[]> buffer;
		const WAVEFORMATEX *format;
		const uint8_t *samples;
		size_t sample_bytes;
		xxmi::core::LoopRegion loop_region = {}; // Only a wav can name one
	};

	// Throws a std::exception whose text says why, in words a mod author can act on.
	DecodedSound decode_sound_file(const std::wstring &path, xxmi::core::SoundDecoder decoder);

	// Opens the file as decode_sound_file does and throws what that would, but decodes nothing.
	void check_sound_file(const std::wstring &path, xxmi::core::SoundDecoder decoder);
}
