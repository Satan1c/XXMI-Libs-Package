#pragma once

#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <vector>
#include "Core/Sound/StreamedSound.h"
#include "Core/Sound/StreamSession.h"

namespace xxmi::core {

// Several times shorter than the buffered second, and how long a cancelled play may hold its file and voice.
constexpr std::chrono::milliseconds stream_refill_interval{50};

// Feeds every streamed play from one thread.
// It holds a session until that has released what it owns,
// so the release never falls to the thread that cancelled it.
class StreamWorker {
public:
	explicit StreamWorker(StreamHost host);

	// Any thread. Only queues the request, and never waits for a file or the audio thread.
	void Play(std::shared_ptr<StreamSession> session);
	void CountFrames(StreamCount count);

	// The body of the worker thread, which returns only once `stop` asks for it.
	void Run(const std::stop_token &stop);

	// One round of Run: feeds every play, and then counts one length unless a play is waiting or still loading.
	// False if nothing is playing, so that there is nothing to do before the next request.
	bool Step();

private:
	StreamHost host;
	std::vector<std::shared_ptr<StreamSession>> sessions; // Only the worker uses these

	// Guards the two queues, and is never held during anything but queue operations.
	std::mutex mutex;
	std::condition_variable_any requested;
	std::vector<std::shared_ptr<StreamSession>> new_sessions;
	std::deque<StreamCount> counts;

	[[nodiscard]] bool AnyLoading() const;
	void TakeNewSessions();
	std::optional<StreamCount> TakeCount();
	void CountLength(const StreamCount &count) const;
};

}
