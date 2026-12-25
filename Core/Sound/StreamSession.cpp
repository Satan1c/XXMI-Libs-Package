#include "Core/Sound/StreamSession.h"
#include <algorithm>
#include <stdexcept>
#include <utility>
#include "Core/Sound/Sound.h"

namespace xxmi::core {

namespace {

// At least one, so that a buffer can tell the end of the sound from a rate too low for it.
size_t frames_per_buffer(const SoundStreamFormat &format)
{
	return std::max<size_t>(1, static_cast<size_t>(uint64_t{format.sample_rate} * stream_buffer_ms / 1000));
}

}

StreamSession::StreamSession(StreamPlay play) :
	play(std::move(play)),
	begin_ms(this->play.loading_position_ms)
{}

void StreamSession::Cancel()
{
	const std::lock_guard held(mutex);

	status = SoundStatus::STOPPED;

	if (voice)
		voice->Stop();
}

SoundStatus StreamSession::Status() const
{
	const std::lock_guard held(mutex);
	return LockedStatus();
}

double StreamSession::PositionMs() const
{
	const std::lock_guard held(mutex);

	if (status == SoundStatus::STOPPED)
		return 0.0;

	UpdateSamplesPlayed();

	return samples_played ? track_position_ms(begin_ms, samples_played, 0, sample_rate) : begin_ms;
}

bool StreamSession::Advance(const StreamHost &host)
{
	try {
		if (Status() == SoundStatus::LOADING)
			Load(host);

		Refill();
	} catch (const std::exception &error) {
		if (Fail())
			host.report_failure(play.sound_name, error.what());
	}

	if (Active())
		return true;

	Release();
	return false;
}

// Still loading or playing, so neither cancelled nor at its end.
bool StreamSession::Active() const
{
	const SoundStatus now = Status();
	return now == SoundStatus::LOADING || now == SoundStatus::PLAYING;
}

// The voice ends the play, not the file: it still has the last buffers to play.
SoundStatus StreamSession::LockedStatus() const
{
	const bool played_out = status == SoundStatus::PLAYING && all_submitted && !voice->QueuedBuffers();
	return played_out ? SoundStatus::FINISHED : status;
}

// The voice is not trusted to only count up, since a mod's clock must never jump back.
void StreamSession::UpdateSamplesPlayed() const
{
	if (voice)
		samples_played = std::max(samples_played, voice->SamplesPlayed());
}

void StreamSession::Load(const StreamHost &host)
{
	std::unique_ptr<SoundStream> stream = host.open(play.path);

	if (!Active())
		return;

	reader.emplace(std::move(stream), play.start_ms, play.loop);

	if (reader->StartMs() != play.start_ms)
		host.report_start_outside(play.sound_name, play.start_ms);

	if (!Active())
		return;

	// Before the buffers, because it refuses the sample rates that would make them huge.
	std::unique_ptr<SoundVoice> loaded_voice = play.create_voice(reader->Format());

	buffer_frames = frames_per_buffer(reader->Format());
	for (std::vector<uint8_t> &buffer : buffers)
		buffer.resize(buffer_frames * reader->Format().BytesPerFrame());

	SubmitNextBuffer(*loaded_voice);
	StartVoice(std::move(loaded_voice));
}

// The lock orders this with Cancel: a voice cancelled before is not started, and one started before is silenced.
void StreamSession::StartVoice(std::unique_ptr<SoundVoice> loaded_voice)
{
	const std::lock_guard held(mutex);

	voice = std::move(loaded_voice);

	if (status != SoundStatus::LOADING)
		return;

	begin_ms = reader->StartMs();
	sample_rate = reader->Format().sample_rate;

	voice->Start();
	status = SoundStatus::PLAYING;
}

void StreamSession::Refill()
{
	while (Active() && !all_submitted && voice->QueuedBuffers() < stream_buffer_count)
		SubmitNextBuffer(*voice);
}

void StreamSession::SubmitNextBuffer(SoundVoice &target)
{
	std::vector<uint8_t> &buffer = buffers[next_buffer];
	const size_t frames = reader->Read(buffer.data(), buffer_frames);

	if (frames) {
		target.Submit(buffer.data(), frames * reader->Format().BytesPerFrame());
		next_buffer = (next_buffer + 1) % stream_buffer_count;
	}

	if (frames == buffer_frames)
		return;

	// Only now, or the play would look finished between its last two buffers.
	const std::lock_guard held(mutex);
	all_submitted = true;
}

// False if the play was cancelled, so that nobody waits for it any more.
bool StreamSession::Fail()
{
	const std::lock_guard held(mutex);

	if (status == SoundStatus::STOPPED)
		return false;

	status = SoundStatus::FAILED;
	return true;
}

void StreamSession::Release()
{
	std::unique_ptr<SoundVoice> released_voice;

	{
		const std::lock_guard held(mutex);

		status = LockedStatus();
		UpdateSamplesPlayed();
		released_voice = std::move(voice);
	}

	// Outside the lock, because it waits for the audio thread, and before the buffers that thread may be reading.
	released_voice.reset();
	buffers = {};
	reader.reset();

	// It may hold the audio device open, whose release waits for the audio thread as well.
	play.create_voice = nullptr;
}

}
