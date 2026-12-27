#pragma once

#include "Core/Threading/Threading.h"

// The one thread that decodes sounds that were not loaded with the config.
// It is not the streaming thread, whose plays would run dry during a long file.
// It never takes the lock of the engine, and nothing waits for it.
namespace SoundEngine {

	// nullptr with a logged reason if the thread cannot run.
	// The caller holds the lock of the engine.
	xxmi::core::BackgroundWorker *decode_worker();

	// Whether the thread may have started, and so runs until the process ends.
	bool decode_worker_started();
}
