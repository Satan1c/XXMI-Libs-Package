#include "Core/Sound/SoundStream.h"
#include <algorithm>
#include <cwctype>
#include <stdexcept>
#include "Core/Sound/ByteSource.h"
#include "Core/Sound/Mp3Stream.h"
#include "Core/Sound/Sound.h"
#include "Core/Sound/WavStream.h"
#include "Core/Text.h"

namespace xxmi::core {

namespace {

// Such as "M4A", for a path that has an extension.
std::string format_from_extension(const std::wstring &path)
{
	std::wstring name(file_extension(path).substr(1));
	std::transform(name.begin(), name.end(), name.begin(), ::towupper);

	return narrow_low_bytes(name);
}

}

std::unique_ptr<SoundStream> OpenSoundStream(const std::wstring &path)
{
	switch (SoundDecoderFor(path)) {
		case SoundDecoder::WAV: return OpenWavStream(OpenFileBytes(path));
		case SoundDecoder::MP3: return OpenMp3Stream(OpenFileBytes(path));
		case SoundDecoder::MEDIA_FOUNDATION: break;
	}

	throw std::runtime_error(format_from_extension(path) + " files cannot be streamed" + convert_to_streamed_hint);
}

}
