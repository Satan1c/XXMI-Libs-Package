#pragma once

#include <memory>
#include "Core/Sound/ByteSource.h"
#include "Core/Sound/SoundStream.h"

namespace xxmi::core {

// PCM and 32-bit float wavs, whose samples are returned as they are.
// Throws a std::exception whose text says why any other file does not open.
std::unique_ptr<SoundStream> OpenWavStream(std::unique_ptr<ByteSource> bytes);

}
