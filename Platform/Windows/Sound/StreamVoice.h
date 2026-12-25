#pragma once

#include <memory>
#include <Audio.h>
#include <wrl/client.h>
#include "Core/Sound/SoundStream.h"
#include "Core/Sound/SoundVoice.h"

namespace SoundEngine {

	// A voice for one streamed play, which keeps the XAudio2 it was made by.
	// Throws a std::runtime_error if XAudio2 refuses the format.
	std::unique_ptr<xxmi::core::SoundVoice> create_stream_voice(const Microsoft::WRL::ComPtr<IXAudio2> &audio,
			const xxmi::core::SoundStreamFormat &format, float volume, float speed);
}
