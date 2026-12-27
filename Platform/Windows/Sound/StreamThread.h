#pragma once

#include <string>
#include "Core/Sound/StreamWorker.h"

// The one thread that reads, decodes and releases streamed sounds.
// It never takes the lock of the engine, and nothing waits for it.
namespace SoundEngine {

	// Starts the thread on the first call.
	// nullptr with a logged reason if it cannot start.
	// The caller holds the lock of the engine.
	xxmi::core::StreamWorker *stream_worker();

	// Whether the thread ever started, and so runs until the process ends.
	bool stream_worker_started();

	// Keeps the code of a sound thread loaded until the process ends.
	// False with a logged reason if that fails.
	bool pin_module();

	// Any thread.
	void log_stream_failure(const std::wstring &sound_name, const std::wstring &path, const char *reason);
	void log_silence_cut(const std::wstring &sound_name, double start_ms);

	// Any thread. After a reload a sound that still fails is worth a new warning.
	void forget_reported_failures();
}
