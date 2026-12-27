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

void StreamSession::SetVolume(const float volume)
{
	const std::lock_guard held(mutex);

	this->volume = volume;

	if (voice)
		voice->SetVolume(volume);
}

void StreamSession::SetSpeed(const float speed)
{
	const std::lock_guard held(mutex);

	this->speed = speed;

	if (voice)
		voice->SetSpeed(speed);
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

	if (!sample_rate)
		return begin_ms;

	if (begin_ms < 0.0)
		return silent_start_position_ms(begin_ms, samples_played, silence_frames, sample_rate);

	return track_position_ms(begin_ms, samples_played, 0, sample_rate);
}

bool StreamSession::Advance(const StreamHost &host)
{
	try {
		if (Status() == SoundStatus::LOADING)
			Load(host);

		Refill();
	} catch (const std::exception &error) {
		if (Fail())
			host.report_failure(play.sound_name, play.path, error.what());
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
// Nor to stand still once stopped: XAudio2 may finish the pass it is in, so a failed play keeps the count Fail took.
void StreamSession::UpdateSamplesPlayed() const
{
	if (voice && status != SoundStatus::FAILED)
		samples_played = std::max(samples_played, voice->SamplesPlayed());
}

void StreamSession::Load(const StreamHost &host)
{
	if (play.start_ms < 0.0) {
		LoadBehindSilence(host);
		return;
	}

	if (!opened)
		opened = OpenFile(host);

	if (!Active() || !PlayReader::PrepareStart(*opened, play.start_ms))
		return;

	reader.emplace(std::move(opened), play.start_ms, play.loop);

	if (reader->StartMs() != play.start_ms)
		host.report_start_outside(play.sound_name, play.start_ms);

	if (!Active())
		return;

	// Before the buffers, because it refuses the sample rates that would make them huge.
	std::unique_ptr<SoundVoice> loaded_voice = play.create_voice(reader->Format());

	AllocateBuffers();
	SubmitNextBuffer(*loaded_voice);
	StartVoice(std::move(loaded_voice), reader->StartMs(), reader->Format().sample_rate);
}

std::unique_ptr<SoundStream> StreamSession::OpenFile(const StreamHost &host) const
{
	std::unique_ptr<SoundStream> stream = host.open(play.path);
	stream->ShareSeekTable(play.seek_table);

	return stream;
}

// The voice plays while the file is opened, so a slow disk does not delay the clock.
// If the silence runs out first, the voice waits for the first buffer at position 0.
void StreamSession::LoadBehindSilence(const StreamHost &host)
{
	StartSilence(host);

	if (!Active())
		return;

	std::unique_ptr<SoundStream> stream = OpenFile(host);

	if (!Active())
		return;

	if (stream->Format() != play.format)
		throw std::runtime_error("its sample rate, channels or sample format changed since the ini was loaded");

	reader.emplace(std::move(stream), 0.0, play.loop);
	AllocateBuffers();
}

void StreamSession::StartSilence(const StreamHost &host)
{
	const double start_ms = play.loading_position_ms;

	if (start_ms != play.start_ms)
		host.report_silence_cut(play.sound_name, play.start_ms);

	// Before the silence, for the same reason as before the buffers in Load.
	std::unique_ptr<SoundVoice> silent_voice = play.create_voice(play.format);

	silence.emplace(start_ms, play.format);
	silence->Submit([&silent_voice](const uint8_t *samples, const size_t bytes) { silent_voice->Submit(samples, bytes); });
	StartVoice(std::move(silent_voice), start_ms, play.format.sample_rate);
}

void StreamSession::AllocateBuffers()
{
	buffer_frames = frames_per_buffer(reader->Format());

	for (std::vector<uint8_t> &buffer : buffers)
		buffer.resize(buffer_frames * reader->Format().BytesPerFrame());
}

// The lock orders this with Cancel: a voice cancelled before is not started, and one started before is silenced.
void StreamSession::StartVoice(std::unique_ptr<SoundVoice> loaded_voice, const double start_ms, const uint32_t rate)
{
	const std::lock_guard held(mutex);

	voice = std::move(loaded_voice);

	if (status != SoundStatus::LOADING)
		return;

	begin_ms = start_ms;

	voice->SetVolume(volume);
	voice->SetSpeed(speed);
	voice->Start();

	sample_rate = rate;
	silence_frames = silence ? silence->Frames() : 0;
	status = SoundStatus::PLAYING;
}

// The voice plays in order, so while it still counts silent buffers, every submitted one is queued too.
bool StreamSession::WantsBuffer() const
{
	return std::min<uint64_t>(voice->QueuedBuffers(), submitted_buffers) < stream_buffer_count;
}

void StreamSession::Refill()
{
	while (voice && Active() && !all_submitted && WantsBuffer())
		SubmitNextBuffer(*voice);
}

void StreamSession::SubmitNextBuffer(SoundVoice &target)
{
	std::vector<uint8_t> &buffer = buffers[next_buffer];
	const size_t frames = reader->Read(buffer.data(), buffer_frames);

	if (frames) {
		target.Submit(buffer.data(), frames * reader->Format().BytesPerFrame());
		next_buffer = (next_buffer + 1) % stream_buffer_count;
		submitted_buffers++;
	}

	if (frames == buffer_frames)
		return;

	// Only now, or the play would look finished between its last two buffers.
	const std::lock_guard held(mutex);
	all_submitted = true;
}

// False if the play was cancelled, so that nobody waits for it any more.
// Silences the voice here, because its release has to wait until the failure is logged.
bool StreamSession::Fail()
{
	const std::lock_guard held(mutex);

	if (status == SoundStatus::STOPPED)
		return false;

	if (voice)
		voice->Stop();

	// Before the status, which ends the updates.
	UpdateSamplesPlayed();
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
	silence.reset();
	buffers = {};
	reader.reset();
	opened.reset();

	// It may hold the audio device open, whose release waits for the audio thread as well.
	play.create_voice = nullptr;
}

}
