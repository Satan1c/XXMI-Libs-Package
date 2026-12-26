#include "Platform/Windows/Sound/StreamVoice.h"
#include <cstdio>
#include <stdexcept>
#include <mmreg.h>

using Microsoft::WRL::ComPtr;

namespace SoundEngine {

	static void throw_if_failed(const HRESULT hr, const char *action)
	{
		if (SUCCEEDED(hr))
			return;

		char message[96];
		snprintf(message, sizeof(message), "XAudio2 cannot %s: 0x%08x", action, static_cast<unsigned>(hr));
		throw std::runtime_error(message);
	}

	static WAVEFORMATEX wave_format(const xxmi::core::SoundStreamFormat &format)
	{
		WAVEFORMATEX wave = {};

		wave.wFormatTag = format.is_float ? WAVE_FORMAT_IEEE_FLOAT : WAVE_FORMAT_PCM;
		wave.nChannels = format.channels;
		wave.nSamplesPerSec = format.sample_rate;
		wave.nAvgBytesPerSec = format.sample_rate * format.BytesPerFrame();
		wave.nBlockAlign = static_cast<WORD>(format.BytesPerFrame());
		wave.wBitsPerSample = format.bits_per_sample;

		return wave;
	}

	class StreamVoice final : public xxmi::core::SoundVoice {
	public:
		StreamVoice(const ComPtr<IXAudio2> &audio, const xxmi::core::SoundStreamFormat &format) :
			audio(audio)
		{
			const WAVEFORMATEX wave = wave_format(format);
			throw_if_failed(audio->CreateSourceVoice(&voice, &wave), "create a voice");
		}

		~StreamVoice() override
		{
			voice->DestroyVoice();
		}

		void Submit(const uint8_t *samples, const size_t bytes) override
		{
			XAUDIO2_BUFFER buffer = {};

			// Not flagged XAUDIO2_END_OF_STREAM, not even the last one:
			// SamplesPlayed starts again from 0 after such a buffer, and the position would jump back.
			buffer.AudioBytes = static_cast<UINT32>(bytes);
			buffer.pAudioData = samples;

			throw_if_failed(voice->SubmitSourceBuffer(&buffer), "queue a buffer");
		}

		void Start() override
		{
			throw_if_failed(voice->Start(0), "start the voice");
		}

		void Stop() override
		{
			voice->Stop(0);
		}

		void SetVolume(const float volume) override
		{
			voice->SetVolume(volume);
		}

		void SetSpeed(const float speed) override
		{
			voice->SetFrequencyRatio(speed);
		}

		[[nodiscard]] uint32_t QueuedBuffers() const override
		{
			XAUDIO2_VOICE_STATE state;

			voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
			return state.BuffersQueued;
		}

		[[nodiscard]] uint64_t SamplesPlayed() const override
		{
			XAUDIO2_VOICE_STATE state;

			voice->GetState(&state);
			return state.SamplesPlayed;
		}

	private:
		// An engine reset drops only DirectXTK's reference,
		// so this one keeps the XAudio2 and the voice valid until the worker is done with them.
		ComPtr<IXAudio2> audio;
		IXAudio2SourceVoice *voice = nullptr;
	};

	std::unique_ptr<xxmi::core::SoundVoice> create_stream_voice(const ComPtr<IXAudio2> &audio,
			const xxmi::core::SoundStreamFormat &format)
	{
		return std::make_unique<StreamVoice>(audio, format);
	}
}
