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

// Sums many short slices of one phase so they log as one line.
// For steps repeated per item of a recursive walk.
class AccumulatedPhaseTimer {
public:
	explicit AccumulatedPhaseTimer(const char *name) : name(name) {}

	class Slice {
	public:
		explicit Slice(AccumulatedPhaseTimer &owner) : owner(owner)
		{
			QueryPerformanceCounter(&start);
		}

		~Slice()
		{
			LARGE_INTEGER end;

			QueryPerformanceCounter(&end);
			owner.ticks += end.QuadPart - start.QuadPart;
			owner.slices++;
		}

		Slice(const Slice &) = delete;
		Slice &operator=(const Slice &) = delete;

	private:
		AccumulatedPhaseTimer &owner;
		LARGE_INTEGER start;
	};

	void Log() const
	{
		LARGE_INTEGER frequency;

		QueryPerformanceFrequency(&frequency);

		const double ms = ticks * 1000.0 / frequency.QuadPart;
		LogInfo("Reload phase %s: %.3f ms (%u directories)\n", name, ms, slices);
	}

private:
	const char *name;
	LONGLONG ticks = 0;
	unsigned slices = 0;
};
