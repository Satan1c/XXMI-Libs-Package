#pragma once

#include <memory>
#include "Core/Sound/ByteSource.h"
#include "Core/Sound/SoundStream.h"

namespace xxmi::core {

// An MP3 decoded to 16-bit PCM, without the delay and padding its encoder added.
// Throws a std::exception whose text says why any other file does not open.
std::unique_ptr<SoundStream> OpenMp3Stream(std::unique_ptr<ByteSource> bytes);

}
