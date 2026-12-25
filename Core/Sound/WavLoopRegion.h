#pragma once

#include "Core/Sound/ByteSource.h"
#include "Core/Sound/Sound.h"

namespace xxmi::core {

// The loop region a wav names in its wsmp or smpl chunk, or a length of 0 if it names none.
// DirectXTK looks for it in the same order, so that a stream loops as a sound in memory does.
// It is not checked against the audio: see usable_loop_region.
LoopRegion FindWavLoopRegion(ByteSource &bytes);

}
