#include "Core/Sound/SoundStream.h"
#include <stdexcept>
#include "Core/Sound/ByteSource.h"
#include "Core/Sound/Mp3Stream.h"
#include "Core/Sound/Sound.h"
#include "Core/Sound/WavStream.h"

namespace xxmi::core {

std::unique_ptr<SoundStream> OpenSoundStream(const std::wstring &path)
{
	switch (SoundDecoderFor(path)) {
		case SoundDecoder::WAV: return OpenWavStream(OpenFileBytes(path));
		case SoundDecoder::MP3: return OpenMp3Stream(OpenFileBytes(path));
		case SoundDecoder::MEDIA_FOUNDATION: break;
	}

	throw std::runtime_error("AAC, M4A and WMA files cannot be streamed - convert it to MP3 or WAV");
}

}
