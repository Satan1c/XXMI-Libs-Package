#pragma once

#include <windows.h>

#include "../../Common/log.h"

// Logs how long one phase of a long operation (the config reload) took,
// when it goes out of scope.
// Only constructed on those paths, so it costs nothing in normal rendering.
class ScopedPhaseTimer {
public:
	explicit ScopedPhaseTimer(const char *name) : name(name)
	{
		QueryPerformanceCounter(&start);
	}

	~ScopedPhaseTimer()
	{
		LARGE_INTEGER end, frequency;

		QueryPerformanceCounter(&end);
		QueryPerformanceFrequency(&frequency);

		const double ms = (end.QuadPart - start.QuadPart) * 1000.0 / frequency.QuadPart;
		LogInfo("Reload phase %s: %.3f ms\n", name, ms);
	}

	ScopedPhaseTimer(const ScopedPhaseTimer &) = delete;
	ScopedPhaseTimer &operator=(const ScopedPhaseTimer &) = delete;

private:
	const char *name;
	LARGE_INTEGER start;
};
