#pragma once

#include "../State/HuntingState.h"

namespace xxmi::hunting {

// Starts over with a fresh set of visited buffers and shaders.
// The caller must hold the hunting lock.
void TimeoutHuntingBuffers(HuntingState &hunting);

// Drops the visited vertex and index buffers not seen for overlay_buffer_hash_lifetime frames.
// The caller must hold the hunting lock.
void PurgeStaleVisitedBuffers(HuntingState &hunting, unsigned frame_no);

}
