#include "Platform/Windows/Sound/StreamThread.h"
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include "Core/Logging/log.h"

namespace SoundEngine {

	static xxmi::core::StreamWorker *worker = nullptr;

	void log_stream_failure(const std::wstring &sound_name, const std::wstring &path, const char *reason)
	{
		LogOverlayW(LOG_WARNING, L"Sound: cannot stream %ls for [%ls]: %hs\n", path.c_str(), sound_name.c_str(), reason);
	}

	// Its own lock: the worker never takes the one of the engine.
	static std::mutex reported_mutex;
	static std::set<std::pair<std::wstring, std::string>> reported;

	void forget_reported_failures()
	{
		const std::lock_guard<std::mutex> held(reported_mutex);

		reported.clear();
	}

	static bool is_first_report(const std::wstring &sound_name, const char *reason)
	{
		const std::lock_guard<std::mutex> held(reported_mutex);

		return reported.emplace(sound_name, reason).second;
	}

	// Worker only. A sound that fails does so on every play, and one warning on the overlay is enough.
	static void report_failure_once(const std::wstring &sound_name, const std::wstring &path, const char *reason)
	{
		if (is_first_report(sound_name, reason))
			log_stream_failure(sound_name, path, reason);
		else
			LogInfo("Sound: cannot stream [%S] again: %s\n", sound_name.c_str(), reason);
	}

	static void log_start_outside(const std::wstring &sound_name, const double start_ms)
	{
		LogInfo("Sound: start offset %g ms is outside [%S], playing from the start\n", start_ms, sound_name.c_str());
	}

	static void log_silence_cut(const std::wstring &sound_name, const double start_ms)
	{
		LogWarning("Sound: start offset %g ms of [%S] is below the limit, starting at %g ms\n",
				start_ms, sound_name.c_str(), -xxmi::core::max_silence_ms);
	}

	// A FreeLibrary would otherwise unload the code the thread runs,
	// and joining it from DllMain would wait forever under the loader lock.
	static bool pin_module()
	{
		HMODULE pinned_module = nullptr;

		if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
				reinterpret_cast<LPCWSTR>(&pin_module), &pinned_module))
			return true;

		LogInfo("Sound: cannot pin the module for streaming: %u\n", GetLastError());
		return false;
	}

	static xxmi::core::StreamWorker *start_worker()
	{
		if (!pin_module())
			return nullptr;

		auto starting = std::make_unique<xxmi::core::StreamWorker>(xxmi::core::StreamHost{
			.open = xxmi::core::OpenSoundStream,
			.report_failure = report_failure_once,
			.report_start_outside = log_start_outside,
			.report_silence_cut = log_silence_cut,
		});

		try {
			std::thread([running = starting.get()] { running->Run(std::stop_token{}); }).detach();
		} catch (const std::system_error &e) {
			LogInfo("Sound: cannot start the streaming thread: %s\n", e.what());
			return nullptr;
		}

		// Leaked on purpose: the process ends by killing the thread wherever it is,
		// so its mutexes may be held forever, and its state must not be destroyed or locked after that.
		return starting.release();
	}

	xxmi::core::StreamWorker *stream_worker()
	{
		if (!worker)
			worker = start_worker();

		return worker;
	}

	bool stream_worker_started()
	{
		return worker != nullptr;
	}
}
