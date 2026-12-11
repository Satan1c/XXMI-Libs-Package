#pragma once

#include <cstdint>
#include "../FpsCounter.h"

struct TimingState
{
	uint64_t ticks_at_launch = 0;
	uint64_t gSystemTickCount = 0;
	float gTime = 0;
	float gFrameTime = 0;
	FPSCounter gFPSCounter{ 0.1f, 1.0f };
	unsigned frame_no = 0;
};
