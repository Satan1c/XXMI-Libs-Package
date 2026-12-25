#include "Core/Sound/StreamedSound.h"
#include <limits>
#include <utility>
#include "Core/Sound/Sound.h"

namespace xxmi::core {

StreamedSound::StreamedSound(std::wstring name, std::wstring path, const bool loop, const SoundStream &opened) :
	name(std::move(name)),
	path(std::move(path)),
	loop(loop),
	sample_rate(opened.Format().sample_rate),
	length(std::make_shared<StreamLength>(opened.TotalFrames().value_or(0)))
{}

StreamedSound::~StreamedSound()
{
	Stop();
}

std::shared_ptr<StreamSession> StreamedSound::Play(const double start_ms, CreateSoundVoice create_voice)
{
	Stop();

	const uint64_t frames = LengthKnown() ? length->load() : std::numeric_limits<uint32_t>::max();
	uint32_t frame;
	const bool inside = offset_to_sample(start_ms, sample_rate, static_cast<size_t>(frames), &frame);

	session = std::make_shared<StreamSession>(StreamPlay{
		.sound_name = name,
		.path = path,
		.start_ms = start_ms,
		.loading_position_ms = inside ? start_ms : 0.0,
		.loop = loop,
		.create_voice = std::move(create_voice),
	});

	return session;
}

void StreamedSound::Stop()
{
	if (session)
		session->Cancel();

	session.reset();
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
	return static_cast<double>(length->load() * 1000 / sample_rate);
}

bool StreamedSound::LengthKnown() const
{
	return length->load() != 0;
}

StreamCount StreamedSound::CountRequest() const
{
	return {.sound_name = name, .path = path, .length = length};
}

}
