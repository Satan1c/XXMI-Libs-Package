#include "Platform/Windows/Sound/DecodeThread.h"
#include "Platform/Windows/Sound/StreamThread.h"

namespace SoundEngine {

	static xxmi::core::BackgroundWorker *worker = nullptr;

	xxmi::core::BackgroundWorker *decode_worker()
	{
		// Leaked on purpose, like the streaming thread:
		// joining it from DllMain would wait forever under the loader lock.
		if (!worker && pin_module())
			worker = new xxmi::core::BackgroundWorker();

		return worker;
	}

	bool decode_worker_started()
	{
		return worker != nullptr;
	}
}
