#include "Core/Sound/StreamedSound.h"
#include <algorithm>
#include <limits>
#include <utility>
#include "Core/Sound/Sound.h"

namespace xxmi::core {

StreamedSound::StreamedSound(std::wstring name, std::wstring path, const bool loop, const SoundStream &opened) :
	name(std::move(name)),
	path(std::move(path)),
	loop(loop),
	format(opened.Format()),
	length(std::make_shared<StreamLength>(opened.TotalFrames().value_or(0))),
	seek_table(opened.SeekTable())
{}

StreamedSound::~StreamedSound()
{
	Stop();
}

std::shared_ptr<StreamSession> StreamedSound::Play(const double start_ms, CreateSoundVoice create_voice)
{
	Stop();

	session = std::make_shared<StreamSession>(StreamPlay{
		.sound_name = name,
		.path = path,
		.format = format,
		.start_ms = start_ms,
		.loading_position_ms = LoadingPositionMs(start_ms),
		.loop = loop,
		.create_voice = std::move(create_voice),
		.seek_table = seek_table,
	});

	return session;
}

void StreamedSound::Stop()
{
	if (session)
		session->Cancel();

	session.reset();
}

void StreamedSound::SetVolume(const float volume)
{
	if (session)
		session->SetVolume(volume);
}

void StreamedSound::SetSpeed(const float speed)
{
	if (session)
		session->SetSpeed(speed);
}

SoundStatus StreamedSound::Status() const
{
	return session ? session->Status() : SoundStatus::STOPPED;
}

double StreamedSound::PositionMs() const
{
	return session ? session->PositionMs() : 0.0;
}

double StreamedSound::LengthMs() const
{
	return static_cast<double>(length->load() * 1000 / format.sample_rate);
}

bool StreamedSound::LengthKnown() const
{
	return length->load() != 0;
}

StreamCount StreamedSound::CountRequest() const
{
	return {.sound_name = name, .path = path, .length = length};
}

double StreamedSound::LoadingPositionMs(const double start_ms) const
{
	if (start_ms < 0.0)
		return std::max(start_ms, -max_silence_ms);

	const uint64_t frames = LengthKnown() ? length->load() : std::numeric_limits<uint32_t>::max();
	uint32_t frame;

	return offset_to_sample(start_ms, format.sample_rate, static_cast<size_t>(frames), &frame) ? start_ms : 0.0;
}

}
