#include "Platform/Windows/Sound/SoundFile.h"
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#include <xaudio2.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <vector>
#include "Core/Logging/log.h"
#include "Core/Sound/WavAudio.h"
#include "Core/Sound/WavLoopRegion.h"
#include "ThirdPartyLibs/dr_libs/dr_mp3.h"

namespace SoundEngine {

	// XAudio2 takes no more in one buffer, and a sound is played from one.
	static constexpr size_t max_pcm_bytes = XAUDIO2_MAX_BUFFER_BYTES;
	static constexpr size_t sample_alignment = 16;
	static constexpr const char *format_change_error = "its audio format changes part way";

	static void append_pcm(std::vector<uint8_t> *pcm, const void *data, const size_t bytes)
	{
		if (!xxmi::core::fits_sound_buffer(pcm->size(), bytes, max_pcm_bytes))
			throw std::runtime_error("it decodes to more than the 2 GB XAudio2 takes");

		const auto *start = static_cast<const uint8_t *>(data);
		pcm->insert(pcm->end(), start, start + bytes);
	}

	static size_t aligned_samples_offset(const size_t format_bytes)
	{
		return (format_bytes + sample_alignment - 1) / sample_alignment * sample_alignment;
	}

	static DecodedSound pack_sound(const WAVEFORMATEX &format, const size_t format_bytes, const std::vector<uint8_t> &pcm)
	{
		if (!xxmi::core::holds_whole_samples(pcm.size(), format.nBlockAlign))
			throw std::runtime_error("it holds no complete audio");

		const size_t offset = aligned_samples_offset(format_bytes);
		auto buffer = std::make_unique_for_overwrite<uint8_t[]>(offset + pcm.size());

		std::memcpy(buffer.get(), &format, format_bytes);
		std::memcpy(buffer.get() + offset, pcm.data(), pcm.size());

		const auto *stored_format = reinterpret_cast<const WAVEFORMATEX *>(buffer.get());
		const uint8_t *samples = buffer.get() + offset;

		return {.buffer = std::move(buffer), .format = stored_format, .samples = samples, .sample_bytes = pcm.size()};
	}
}

namespace SoundEngine {

	// Does what DirectXTK does with a path, which would also tie the file to the engine while it is read.
	static DecodedSound read_wav(const std::wstring &path)
	{
		const std::unique_ptr<xxmi::core::ByteSource> file = xxmi::core::OpenFileBytes(path);
		const xxmi::core::WavAudio wav = xxmi::core::FindWavAudio(*file);

		// The shortest fmt chunk ends before cbSize, which then has to read as 0.
		const size_t format_bytes = std::max(static_cast<size_t>(wav.format.bytes), sizeof(WAVEFORMATEX));
		const size_t offset = aligned_samples_offset(format_bytes);
		const auto sample_bytes = static_cast<size_t>(wav.samples.bytes);
		auto buffer = std::make_unique<uint8_t[]>(offset + sample_bytes);

		file->ReadAt(wav.format.offset, buffer.get(), static_cast<size_t>(wav.format.bytes));
		file->ReadAt(wav.samples.offset, buffer.get() + offset, sample_bytes);

		const auto *format = reinterpret_cast<const WAVEFORMATEX *>(buffer.get());
		const uint8_t *samples = buffer.get() + offset;

		return {
			.buffer = std::move(buffer),
			.format = format,
			.samples = samples,
			.sample_bytes = sample_bytes,
			.loop_region = xxmi::core::FindWavLoopRegion(*file),
		};
	}
}

namespace SoundEngine {

	// 384 is the shortest MPEG audio frame, a Layer I one: a read ends within one newly decoded frame,
	// so a format change is seen.
	// Only the first read, which skips the encoder delay, can return audio from two new frames.
	static constexpr size_t mp3_chunk_frames = 384;
	static constexpr size_t mp3_max_channels = 2;

	static WAVEFORMATEX pcm16_format(const drmp3 &decoder)
	{
		WAVEFORMATEX format = {};

		format.wFormatTag = WAVE_FORMAT_PCM;
		format.nChannels = static_cast<WORD>(decoder.channels);
		format.nSamplesPerSec = decoder.sampleRate;
		format.wBitsPerSample = 16;
		format.nBlockAlign = static_cast<WORD>(format.nChannels * sizeof(drmp3_int16));
		format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;

		return format;
	}

	// dr_mp3 keeps the first frame's format and does not convert a later one,
	// and only these fields, which each decoded frame sets, show the difference.
	static void check_mp3_frame_format(const drmp3 &decoder)
	{
		if (decoder.mp3FrameChannels != decoder.channels || decoder.mp3FrameSampleRate != decoder.sampleRate)
			throw std::runtime_error(format_change_error);
	}

	using Mp3Cleanup = std::unique_ptr<drmp3, decltype(&drmp3_uninit)>;

	static Mp3Cleanup open_mp3(drmp3 &decoder, const std::wstring &path)
	{
		if (!drmp3_init_file_w(&decoder, path.c_str(), nullptr))
			throw std::runtime_error("it holds no MP3 audio");

		Mp3Cleanup cleanup(&decoder, drmp3_uninit);

		if (!decoder.channels || decoder.channels > mp3_max_channels || !decoder.sampleRate)
			throw std::runtime_error("its MP3 header has a bad channel count or sample rate");

		return cleanup;
	}

	static void check_mp3_file(const std::wstring &path)
	{
		drmp3 decoder;

		open_mp3(decoder, path);
	}

	static DecodedSound decode_mp3(const std::wstring &path)
	{
		drmp3 decoder;
		const Mp3Cleanup cleanup = open_mp3(decoder, path);
		const WAVEFORMATEX format = pcm16_format(decoder);
		std::vector<uint8_t> pcm;
		drmp3_int16 chunk[mp3_chunk_frames * mp3_max_channels];

		while (const drmp3_uint64 frames = drmp3_read_pcm_frames_s16(&decoder, mp3_chunk_frames, chunk)) {
			check_mp3_frame_format(decoder);
			append_pcm(&pcm, chunk, static_cast<size_t>(frames) * format.nBlockAlign);
		}

		return pack_sound(format, sizeof(format), pcm);
	}
}

namespace SoundEngine {

	using Microsoft::WRL::ComPtr;

	static constexpr DWORD audio_stream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);
	static constexpr DWORD all_streams = static_cast<DWORD>(MF_SOURCE_READER_ALL_STREAMS);

	static void check_media(const HRESULT hr, const char *step)
	{
		char message[128];

		if (SUCCEEDED(hr))
			return;

		std::snprintf(message, sizeof(message), "Media Foundation could not %s (0x%08lx)", step, static_cast<unsigned long>(hr));
		throw std::runtime_error(message);
	}

	// For a destructor, which cannot throw.
	static void log_failed_cleanup(const HRESULT hr, const char *step)
	{
		if (FAILED(hr))
			LogInfo("Sound: Media Foundation did not %s (0x%08lx)\n", step, static_cast<unsigned long>(hr));
	}

	[[noreturn]] static void throw_media_missing(const DWORD error)
	{
		char message[128];

		std::snprintf(message, sizeof(message),
				"Media Foundation is missing (error %lu), Windows N needs the Media Feature Pack", error);
		throw std::runtime_error(message);
	}

	// Loaded at run time:
	// Windows N has no Media Foundation, and an import would stop this DLL from loading there.
	class SystemModule {
	public:
		explicit SystemModule(const wchar_t *name) : module(LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32))
		{
			if (!module)
				throw_media_missing(GetLastError());
		}

		~SystemModule() { FreeLibrary(module); }

		SystemModule(const SystemModule &) = delete;
		SystemModule &operator=(const SystemModule &) = delete;

		template<typename Function>
		Function resolve(const char *name) const
		{
			const FARPROC proc = GetProcAddress(module, name);
			if (!proc)
				throw_media_missing(GetLastError());

			return reinterpret_cast<Function>(proc);
		}

	private:
		HMODULE module;
	};

	class ComScope {
	public:
		ComScope() : result(CoInitializeEx(nullptr, COINIT_MULTITHREADED))
		{
			// The game may already have made this thread a single threaded apartment.
			if (result != RPC_E_CHANGED_MODE)
				check_media(result, "start COM");
		}

		~ComScope()
		{
			if (SUCCEEDED(result))
				CoUninitialize();
		}

		ComScope(const ComScope &) = delete;
		ComScope &operator=(const ComScope &) = delete;

	private:
		HRESULT result;
	};

	// Media Foundation from its startup to its shutdown.
	class MediaFoundation {
		SystemModule platform{L"mfplat.dll"};
		SystemModule readwrite{L"mfreadwrite.dll"};
		decltype(&MFShutdown) shutdown = platform.resolve<decltype(&MFShutdown)>("MFShutdown");

	public:
		decltype(&MFCreateMediaType) create_type =
				platform.resolve<decltype(&MFCreateMediaType)>("MFCreateMediaType");
		decltype(&MFCreateWaveFormatExFromMFMediaType) create_wave_format =
				platform.resolve<decltype(&MFCreateWaveFormatExFromMFMediaType)>("MFCreateWaveFormatExFromMFMediaType");
		decltype(&MFCreateSourceReaderFromURL) open_reader =
				readwrite.resolve<decltype(&MFCreateSourceReaderFromURL)>("MFCreateSourceReaderFromURL");

		MediaFoundation()
		{
			const auto startup = platform.resolve<decltype(&MFStartup)>("MFStartup");
			check_media(startup(MF_VERSION, MFSTARTUP_NOSOCKET), "start");
		}

		~MediaFoundation() { log_failed_cleanup(shutdown(), "shut down"); }

		MediaFoundation(const MediaFoundation &) = delete;
		MediaFoundation &operator=(const MediaFoundation &) = delete;
	};

	static void select_pcm_output(const MediaFoundation &media, IMFSourceReader *reader)
	{
		check_media(reader->SetStreamSelection(all_streams, FALSE), "deselect the streams");
		check_media(reader->SetStreamSelection(audio_stream, TRUE), "find an audio stream");

		ComPtr<IMFMediaType> wanted;
		check_media(media.create_type(wanted.GetAddressOf()), "create a media type");
		check_media(wanted->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio), "ask for audio");
		check_media(wanted->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM), "ask for PCM");
		check_media(reader->SetCurrentMediaType(audio_stream, nullptr, wanted.Get()), "find a decoder for the audio");
	}

	struct MediaFormat {
		std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> wave;
		UINT32 bytes;

		bool operator==(const MediaFormat &other) const
		{
			return bytes == other.bytes && !std::memcmp(wave.get(), other.wave.get(), bytes);
		}
	};

	static MediaFormat read_current_format(const MediaFoundation &media, IMFSourceReader *reader)
	{
		ComPtr<IMFMediaType> type;
		check_media(reader->GetCurrentMediaType(audio_stream, type.GetAddressOf()), "report the decoded format");

		WAVEFORMATEX *wave = nullptr;
		UINT32 bytes = 0;
		check_media(media.create_wave_format(type.Get(), &wave, &bytes, 0), "describe the decoded format");

		return {.wave = {wave, CoTaskMemFree}, .bytes = bytes};
	}

	// A sound is played in one format, so it can only change before the first audio.
	static void change_format(MediaFormat *format, MediaFormat changed, const bool has_audio)
	{
		if (has_audio && changed != *format)
			throw std::runtime_error(format_change_error);

		*format = std::move(changed);
	}

	static void append_sample(std::vector<uint8_t> *pcm, IMFSample *sample)
	{
		ComPtr<IMFMediaBuffer> buffer;
		check_media(sample->ConvertToContiguousBuffer(buffer.GetAddressOf()), "join the decoded audio");

		BYTE *bytes = nullptr;
		DWORD length = 0;
		check_media(buffer->Lock(&bytes, nullptr, &length), "lock the decoded audio");

		const auto unlock = [](IMFMediaBuffer *locked) { log_failed_cleanup(locked->Unlock(), "unlock the decoded audio"); };
		const std::unique_ptr<IMFMediaBuffer, decltype(unlock)> held(buffer.Get(), unlock);

		append_pcm(pcm, bytes, length);
	}

	static DecodedSound read_sound(const MediaFoundation &media, IMFSourceReader *reader)
	{
		MediaFormat format = read_current_format(media, reader);
		std::vector<uint8_t> pcm;
		DWORD flags = 0;

		while (!(flags & MF_SOURCE_READERF_ENDOFSTREAM)) {
			ComPtr<IMFSample> sample;
			check_media(reader->ReadSample(audio_stream, 0, nullptr, &flags, nullptr, sample.GetAddressOf()), "decode the audio");

			if (flags & MF_SOURCE_READERF_ERROR)
				throw std::runtime_error("Media Foundation stopped on an error in the audio");

			// HE-AAC may report its real rate and channels only once decoding starts.
			// A sample that comes with this flag is already in the new format.
			if (flags & MF_SOURCE_READERF_CURRENTMEDIATYPECHANGED)
				change_format(&format, read_current_format(media, reader), !pcm.empty());

			if (sample)
				append_sample(&pcm, sample.Get());
		}

		return pack_sound(*format.wave, format.bytes, pcm);
	}

	static ComPtr<IMFSourceReader> open_media(const MediaFoundation &media, const std::wstring &path)
	{
		ComPtr<IMFSourceReader> reader;
		check_media(media.open_reader(path.c_str(), nullptr, reader.GetAddressOf()), "open the file");

		select_pcm_output(media, reader.Get());

		return reader;
	}

	static DecodedSound decode_media(const std::wstring &path)
	{
		// Destroyed last to first: the COM objects must go before what they run on.
		const ComScope com;
		const MediaFoundation media;
		const ComPtr<IMFSourceReader> reader = open_media(media, path);

		return read_sound(media, reader.Get());
	}

	static void check_media_file(const std::wstring &path)
	{
		const ComScope com;
		const MediaFoundation media;

		open_media(media, path);
	}
}

namespace SoundEngine {

	DecodedSound decode_sound_file(const std::wstring &path, const xxmi::core::SoundDecoder decoder)
	{
		switch (decoder) {
			case xxmi::core::SoundDecoder::WAV: return read_wav(path);
			case xxmi::core::SoundDecoder::MP3: return decode_mp3(path);
			case xxmi::core::SoundDecoder::MEDIA_FOUNDATION: return decode_media(path);
		}

		throw std::logic_error("unknown sound decoder");
	}

	void check_sound_file(const std::wstring &path, const xxmi::core::SoundDecoder decoder)
	{
		switch (decoder) {
			case xxmi::core::SoundDecoder::WAV:
				xxmi::core::FindWavAudio(*xxmi::core::OpenFileBytes(path));
				break;

			case xxmi::core::SoundDecoder::MP3:
				check_mp3_file(path);
				break;

			case xxmi::core::SoundDecoder::MEDIA_FOUNDATION:
				check_media_file(path);
				break;
		}
	}
}
