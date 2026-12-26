#include "Core/Sound/StreamWorker.h"
#include <algorithm>
#include <iterator>
#include <stdexcept>
#include <utility>

namespace xxmi::core {

StreamWorker::StreamWorker(StreamHost host) : host(std::move(host)) {}

void StreamWorker::Play(std::shared_ptr<StreamSession> session)
{
	{
		const std::lock_guard held(mutex);
		new_sessions.push_back(std::move(session));
	}

	requested.notify_one();
}

void StreamWorker::CountFrames(StreamCount count)
{
	{
		const std::lock_guard held(mutex);
		counts.push_back(std::move(count));
	}

	requested.notify_one();
}

void StreamWorker::Run(const std::stop_token &stop)
{
	const auto has_requests = [this] { return !new_sessions.empty() || !counts.empty(); };

	while (!stop.stop_requested()) {
		const bool playing = Step();
		const auto pause = AnyLoading() ? std::chrono::milliseconds::zero() : stream_refill_interval;
		std::unique_lock held(mutex);

		if (playing)
			requested.wait_for(held, stop, pause, has_requests);
		else
			requested.wait(held, stop, has_requests);
	}
}

bool StreamWorker::Step()
{
	TakeNewSessions();
	std::erase_if(sessions, [this](const std::shared_ptr<StreamSession> &session) { return !session->Advance(host); });

	// Counting would hold up a play that still scans its file.
	if (AnyLoading())
		return true;

	if (const std::optional<StreamCount> count = TakeCount())
		CountLength(*count);

	return !sessions.empty();
}

// A play still loads after its turn only if it has more of its file to scan.
bool StreamWorker::AnyLoading() const
{
	return std::ranges::any_of(sessions, [](const std::shared_ptr<StreamSession> &session) {
		return session->Status() == SoundStatus::LOADING;
	});
}

void StreamWorker::TakeNewSessions()
{
	const std::lock_guard held(mutex);

	sessions.insert(sessions.end(), std::make_move_iterator(new_sessions.begin()), std::make_move_iterator(new_sessions.end()));
	new_sessions.clear();
}

// Empty while a play waits, because counting reads the whole file.
std::optional<StreamCount> StreamWorker::TakeCount()
{
	const std::lock_guard held(mutex);

	if (counts.empty() || !new_sessions.empty())
		return std::nullopt;

	StreamCount count = std::move(counts.front());
	counts.pop_front();

	return count;
}

void StreamWorker::CountLength(const StreamCount &count) const
{
	const std::shared_ptr<StreamLength> length = count.length.lock();

	if (!length)
		return;

	try {
		*length = host.open(count.path)->CountTotalFrames();
	} catch (const std::exception &error) {
		host.report_failure(count.sound_name, count.path, error.what());
	}
}

}
