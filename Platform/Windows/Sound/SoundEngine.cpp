#include "Platform/Windows/Sound/SoundEngine.h"
#include "Platform/Windows/Sound/DecodeThread.h"
#include "Platform/Windows/Sound/SoundFile.h"
#include "Platform/Windows/Sound/StreamThread.h"
#include "Platform/Windows/Sound/StreamVoice.h"
#include "Core/Sound/Sound.h"
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "Core/Logging/log.h"
#include <algorithm>
#include <mutex>
#include <unordered_map>

namespace SoundEngine {

	// The headers are all that is judged, so the rest of the file is not read:
	constexpr DWORD head_size = 64 * 1024;

	static bool read_head(const std::wstring &path, std::vector<uint8_t> *head, DWORD *error)
	{
		HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
				OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		DWORD read = 0;

		if (file == INVALID_HANDLE_VALUE) {
			*error = GetLastError();
			return false;
		}

		head->resize(head_size);

		if (!ReadFile(file, head->data(), static_cast<DWORD>(head->size()), &read, nullptr))
			*error = GetLastError();

		CloseHandle(file);
		head->resize(read);

		return !*error;
	}

	std::wstring load_problem(const std::wstring &path, const xxmi::core::SoundDecoder decoder, const char *reason)
	{
		std::vector<uint8_t> head;
		DWORD error = 0;
		wchar_t detail[64];

		if (!read_head(path, &head, &error)) {
			swprintf_s(detail, L"it cannot be read (error %u)", error);
			return detail;
		}

		if (decoder == xxmi::core::SoundDecoder::WAV)
			return xxmi::core::DescribeWavProblem(head);

		return std::wstring(reason, reason + std::strlen(reason));
	}
}

namespace SoundEngine {

	using xxmi::core::SoundStatus;

	// The lock over the engine, the sounds it loaded and the sections below.
	// Which functions take it is laid out in the header;
	// everything static here assumes it is already held.
	static std::mutex &lock()
	{
		static std::mutex mutex;
		return mutex;
	}

	// Destroyed by the CRT on FreeLibrary, under the loader lock.
	// An explicit shutdown from DllMain was deliberately removed upstream,
	// and no safe point is left to put it back.
	static std::unique_ptr<DirectX::AudioEngine> engine;
	static std::unordered_map<std::wstring, std::unique_ptr<Sound>> sounds;
	static std::unordered_map<std::wstring, std::unique_ptr<SoundSection>> sections;

	// Destroyed before the three above, whose destructors must not run once a sound thread has started:
	// that thread pins the module, so this is the end of the process,
	// which may have killed it while it held a lock they would wait for.
	static struct LeakWithSoundThreads {
		~LeakWithSoundThreads()
		{
			if (!stream_worker_started() && !decode_worker_started())
				return;

			for (auto &section : sections)
				static_cast<void>(section.second.release());

			for (auto &sound : sounds)
				static_cast<void>(sound.second.release());

			static_cast<void>(engine.release());
		}
	} leak_with_sound_threads;

	// Leaked as well, for the same reason.
	static xxmi::core::SoundLoader<DecodedSound> &loader()
	{
		static auto *const loader = new xxmi::core::SoundLoader<DecodedSound>([](const std::wstring &path) {
			return decode_sound_file(path, xxmi::core::SoundDecoderFor(path));
		});

		return *loader;
	}

	// Set once the engine has been asked for, whether or not it came up:
	// a machine with no audio device must not be asked again every frame.
	static bool attempted = false;
	// Counts the engine resets, since a reset takes every voice down with it.
	static uint32_t engine_generation = 0;
	// True from a logged reset failure until the next successful reset,
	// so the retries do not log the same outage again.
	static bool reset_failure_logged = false;
	// When the last reset was tried, to space out the retries:
	static LARGE_INTEGER last_reset = {};
	// A reset builds a new XAudio2, which is too much for every frame.
	static constexpr double device_retry_ms = 1000.0;

	// Both maps below are keyed in lower case:
	// an ini may name a sound in whatever case it likes, as it may a resource,
	// and a path on Windows is case insensitive as well.
	static std::wstring key_of(const std::wstring &name)
	{
		std::wstring key(name);

		std::transform(key.begin(), key.end(), key.begin(), ::towlower);
		return key;
	}

	// Milliseconds the performance counter has advanced since `from`.
	static double elapsed_ms(const LARGE_INTEGER &from)
	{
		LARGE_INTEGER now, freq;

		QueryPerformanceCounter(&now);
		QueryPerformanceFrequency(&freq);

		return static_cast<double>(now.QuadPart - from.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
	}

	static DirectX::AudioEngine *get_engine()
	{
		LARGE_INTEGER before;

		if (attempted)
			return engine.get();

		attempted = true;

		QueryPerformanceCounter(&before);

#if _DEBUG
		const DirectX::AUDIO_ENGINE_FLAGS flags = DirectX::AudioEngine_Default | DirectX::AudioEngine_Debug;
#else
		const DirectX::AUDIO_ENGINE_FLAGS flags = DirectX::AudioEngine_Default;
#endif

		try {
			engine = std::make_unique<DirectX::AudioEngine>(flags);
		} catch (const std::exception &e) {
			LogInfo("Sound: audio engine unavailable: %s\n", e.what());
			return nullptr;
		}

		// No audio device is not an error:
		// DirectXTK runs silent, and sound_engine_update() asks for a device again.
		LogInfo("Sound: audio engine started in %.1fms%s\n", elapsed_ms(before),
				engine->IsAudioDevicePresent() ? "" : " (no audio device, silent)");
		return engine.get();
	}

	bool Started()
	{
		const std::lock_guard<std::mutex> held(lock());

		return !!engine;
	}

	// SoundEffect takes the decoded buffer over, with the format and samples inside it.
	static std::unique_ptr<DirectX::SoundEffect> make_effect(DirectX::AudioEngine *audio, DecodedSound sound)
	{
		return std::make_unique<DirectX::SoundEffect>(audio, sound.buffer, sound.format, sound.samples, sound.sample_bytes,
				sound.loop_region.begin, sound.loop_region.length);
	}

	static std::unique_ptr<DirectX::SoundEffect> load_effect(
			DirectX::AudioEngine *audio, const std::wstring &path, const xxmi::core::SoundDecoder decoder)
	{
		if (decoder == xxmi::core::SoundDecoder::WAV)
			return std::make_unique<DirectX::SoundEffect>(audio, path.c_str());

		return make_effect(audio, decode_sound_file(path, decoder));
	}

	static void remember_unloadable(const std::wstring &path, const char *reason)
	{
		LogOverlayW(LOG_NOTICE, L"Sound: cannot load %ls: %ls\n", path.c_str(),
				load_problem(path, xxmi::core::SoundDecoderFor(path), reason).c_str());
		LogInfo("Sound: %s\n", reason);

		// A per draw call sound must not open a missing file every frame.
		sounds.emplace(key_of(path), nullptr);
	}

	// The sound at this path, loaded on the first ask and cached.
	// nullptr with a logged reason if it will not load,
	// so that a missing file is a silent sound rather than a dead mod.
	static Sound *load_locked(const std::wstring &path)
	{
		LARGE_INTEGER before;
		const std::wstring key = key_of(path);

		const auto cached = sounds.find(key);
		if (cached != sounds.end())
			return cached->second.get();

		DirectX::AudioEngine *audio = get_engine();
		if (!audio)
			return nullptr;

		QueryPerformanceCounter(&before);

		std::unique_ptr<DirectX::SoundEffect> effect;
		try {
			effect = load_effect(audio, path, xxmi::core::SoundDecoderFor(path));
		} catch (const std::exception &e) {
			remember_unloadable(path, e.what());
			return nullptr;
		}

		LogInfo("Sound: loaded %S: %zu ms of audio, read in %.1fms\n",
				path.c_str(), effect->GetSampleDurationMS(), elapsed_ms(before));

		const auto added = sounds.emplace(key, std::make_unique<Sound>(std::move(effect)));
		return added.first->second.get();
	}

	// False with a logged reason if there is no thread to decode it.
	static bool request_decode(const std::wstring &path)
	{
		xxmi::core::BackgroundWorker *worker = decode_worker();

		if (!worker)
			return false;

		try {
			loader().Request(*worker, key_of(path), path);
		} catch (const std::exception &e) {
			LogInfo("Sound: cannot start the decoding thread: %s\n", e.what());
			return false;
		}

		return true;
	}

	static void keep_decoded(xxmi::core::SoundLoader<DecodedSound>::Finished finished)
	{
		// A command read later than the request may have loaded the same file.
		if (sounds.contains(finished.key))
			return;

		if (!finished.decoded) {
			remember_unloadable(finished.path, finished.error.c_str());
			return;
		}

		try {
			auto effect = make_effect(engine.get(), std::move(*finished.decoded));

			LogInfo("Sound: loaded %S: %zu ms of audio, read by the decoding thread\n",
					finished.path.c_str(), effect->GetSampleDurationMS());
			sounds.emplace(finished.key, std::make_unique<Sound>(std::move(effect)));
		} catch (const std::exception &e) {
			remember_unloadable(finished.path, e.what());
		}
	}

	static void take_decoded_sounds()
	{
		std::vector<xxmi::core::SoundLoader<DecodedSound>::Finished> decoded = loader().TakeFinished();

		if (decoded.empty())
			return;

		for (auto &finished : decoded)
			keep_decoded(std::move(finished));

		for (const auto &section : sections)
			section.second->StartWaiting();
	}

	// Counted before the reset, which destroys the old XAudio2 and its voices:
	// a Track that sees the new count drops its voice without touching it.
	// A streamed play is stopped instead, so that the worker lets the old XAudio2 go.
	// The failure is logged once per outage, as the update retries until a reset succeeds.
	static void reset_engine()
	{
		const char *failure = "no audio device";
		std::string what;

		engine_generation++;
		QueryPerformanceCounter(&last_reset);

		for (const auto &section : sections)
			section.second->StopStream();

		try {
			if (engine->Reset()) {
				reset_failure_logged = false;
				return;
			}
		} catch (const std::exception &e) {
			what = e.what();
			failure = what.c_str();
		}

		if (!reset_failure_logged)
			LogInfo("Sound: cannot reset the audio engine: %s\n", failure);
		reset_failure_logged = true;
	}

	// Update() throws if its wait on the voice events fails,
	// which must not unwind into the game's Present().
	// Such a failure is no lost device, so there is nothing to reset.
	static bool update_engine()
	{
		static bool failure_logged = false;

		try {
			return engine->Update();
		} catch (const std::exception &e) {
			if (!failure_logged)
				LogInfo("Sound: cannot update the audio engine: %s\n", e.what());
			failure_logged = true;
			return true;
		}
	}

	void sound_engine_update()
	{
		const std::lock_guard<std::mutex> held(lock());

		if (!engine)
			return;

		take_decoded_sounds();

		if (update_engine())
			return;

		// Update() returns false when the device is lost, and for as long as there is none.
		// Reset() takes whatever device is there now:
		// the sounds themselves stay loaded either way.
		if (engine->IsCriticalError()) {
			LogInfo("Sound: audio device lost, resetting\n");
			reset_engine();
			return;
		}

		if (!engine->IsAudioDevicePresent() && elapsed_ms(last_reset) >= device_retry_ms)
			reset_engine();
	}

	// Reads the front of the file only, and closes it again.
	static std::unique_ptr<xxmi::core::StreamedSound> open_streamed(const std::wstring &name, const std::wstring &path, const bool loop)
	{
		try {
			return std::make_unique<xxmi::core::StreamedSound>(name, path, loop, *xxmi::core::OpenSoundStream(path));
		} catch (const std::exception &e) {
			log_stream_failure(name, path, e.what());
			return nullptr;
		}
	}

	SoundSection *Declare(const std::wstring &name, const std::wstring &path,
			const float volume, const float speed, const bool loop, const bool overlap, const bool stream)
	{
		std::unique_ptr<xxmi::core::StreamedSound> streamed = stream ? open_streamed(name, path, loop) : nullptr;

		const std::lock_guard<std::mutex> held(lock());

		const auto added = sections.emplace(key_of(name), std::make_unique<SoundSection>(name, path, volume, speed, loop, overlap));
		SoundSection *section = added.first->second.get();

		// The engine is wanted now, while the ini is being read:
		// a device opening is a few ms, and the first play is inside a frame, where that is a hitch.
		if (stream)
			section->PreloadStream(std::move(streamed));
		else
			get_engine();

		return section;
	}

	SoundSection *Find(const std::wstring &name)
	{
		const std::lock_guard<std::mutex> held(lock());

		const auto found = sections.find(key_of(name));
		return found == sections.end() ? nullptr : found->second.get();
	}

	void check_undecoded_sounds()
	{
		const std::lock_guard<std::mutex> held(lock());

		for (const auto &section : sections)
			section.second->CheckUndecoded();
	}

	void forget_sounds()
	{
		const std::lock_guard<std::mutex> held(lock());

		// The sections own the voices,
		// so they go before the sounds those voices are playing.
		// Commands of the old lists hold a SoundSection* until later in the same load,
		// which is safe as it is for custom resources:
		// the reload runs under the lock on the Present thread, and destroying a command does not touch its section.
		sections.clear();
		sounds.clear();
		loader().Forget();
		forget_reported_failures();

		// A failed start is tried again, once per reload:
		attempted = !!engine;
	}

	SoundSection::SoundSection(const std::wstring &name, const std::wstring &path,
			const float volume, const float speed, const bool loop, const bool overlap) :
		name(name),
		path(path),
		path_key(key_of(path)),
		volume(volume),
		speed(speed),
		loop(loop),
		overlap(overlap)
	{
	}

	void SoundSection::Preload()
	{
		const std::lock_guard<std::mutex> held(lock());

		if (streamed || sound || load_failed)
			return;

		sound = load_locked(path);
		load_failed = !sound;
	}

	void SoundSection::CheckUndecoded()
	{
		if (streamed || Loaded() || load_failed)
			return;

		try {
			check_sound_file(path, xxmi::core::SoundDecoderFor(path));
			LogInfo("Sound: %S is decoded by its first play\n", name.c_str());
		} catch (const std::exception &e) {
			remember_unloadable(path, e.what());
		}
	}

	void SoundSection::PreloadStream(std::unique_ptr<xxmi::core::StreamedSound> opened)
	{
		streamed = std::move(opened);
		load_failed = !streamed;

		if (!streamed)
			return;

		get_engine();

		if (streamed->LengthKnown())
			return;

		if (xxmi::core::StreamWorker *worker = stream_worker())
			worker->CountFrames(streamed->CountRequest());
	}

	Sound *SoundSection::Loaded()
	{
		if (sound || load_failed)
			return sound;

		const auto found = sounds.find(path_key);
		if (found == sounds.end())
			return nullptr;

		sound = found->second.get();
		load_failed = !sound;
		return sound;
	}

	void SoundSection::Play(double start_ms)
	{
		const std::lock_guard<std::mutex> held(lock());

		if (streamed) {
			start_failed = !StartStream(start_ms);
			return;
		}

		if (start_ms < -xxmi::core::max_silence_ms && !overlap) {
			log_silence_cut(name, start_ms);
			start_ms = -xxmi::core::max_silence_ms;
		}

		if (Sound *loaded = Loaded())
			StartLoaded(loaded, start_ms);
		else if (!load_failed)
			StartOnceDecoded(start_ms);
	}

	void SoundSection::StartOnceDecoded(const double start_ms)
	{
		start_failed = !engine || !request_decode(path);

		if (start_failed)
			LogInfo("Sound: cannot play %S\n", name.c_str());
		else
			waiting_start_ms = start_ms;
	}

	void SoundSection::StartWaiting()
	{
		if (!waiting_start_ms)
			return;

		Sound *loaded = Loaded();
		if (!loaded && !load_failed)
			return;

		if (loaded)
			StartLoaded(loaded, *waiting_start_ms);

		waiting_start_ms.reset();
	}

	void SoundSection::StartLoaded(Sound *loaded, const double start_ms)
	{
		if (overlap) {
			// Nothing to seek or restart:
			// each play is its own voice, which the engine takes back at the end.
			loaded->PlayOneShot(volume, speed, 0.0f);
			return;
		}

		start_failed = !track.Start(loaded, loop, volume, speed, start_ms);
		if (start_failed)
			LogInfo("Sound: cannot play %S\n", name.c_str());
	}

	// False if there is no audio device or no worker to play it.
	bool SoundSection::StartStream(const double start_ms)
	{
		const Microsoft::WRL::ComPtr<IXAudio2> audio = engine ? engine->GetInterface() : nullptr;
		xxmi::core::StreamWorker *worker = audio ? stream_worker() : nullptr;

		if (!worker) {
			StopStream();
			LogInfo("Sound: cannot play %S\n", name.c_str());
			return false;
		}

		std::shared_ptr<xxmi::core::StreamSession> play = streamed->Play(start_ms,
				[audio](const xxmi::core::SoundStreamFormat &format) { return create_stream_voice(audio, format); });

		streamed->SetVolume(volume);
		streamed->SetSpeed(speed);
		worker->Play(std::move(play));

		return true;
	}

	float SoundSection::Speed() const
	{
		const std::lock_guard<std::mutex> held(lock());
		return speed;
	}

	float SoundSection::Volume() const
	{
		const std::lock_guard<std::mutex> held(lock());
		return volume;
	}

	void SoundSection::SetSpeed(const float speed)
	{
		const std::lock_guard<std::mutex> held(lock());

		this->speed = speed;
		track.SetSpeed(speed);

		if (streamed)
			streamed->SetSpeed(speed);
	}

	void SoundSection::SetVolume(const float volume)
	{
		const std::lock_guard<std::mutex> held(lock());

		this->volume = volume;
		track.SetVolume(volume);

		if (streamed)
			streamed->SetVolume(volume);
	}

	void SoundSection::StopStream()
	{
		if (streamed)
			streamed->Stop();
	}

	void SoundSection::Stop()
	{
		const std::lock_guard<std::mutex> held(lock());

		start_failed = false;
		waiting_start_ms.reset();
		StopStream();

		if (!overlap)
			track.Stop();
	}

	bool SoundSection::Playing()
	{
		const SoundStatus status = Status();
		return status == SoundStatus::LOADING || status == SoundStatus::PLAYING;
	}

	SoundStatus SoundSection::Status()
	{
		const std::lock_guard<std::mutex> held(lock());

		if (waiting_start_ms)
			return SoundStatus::LOADING;

		const Sound *loaded = Loaded();

		// A one shot has no voice of its own to ask,
		// so the engine's count of the plays still sounding stands in.
		// That count belongs to the file rather than to this section,
		// so two sections naming one file answer for each other.
		if (overlap)
			return loaded && loaded->InUse() ? SoundStatus::PLAYING : SoundStatus::STOPPED;

		if (load_failed || start_failed)
			return SoundStatus::FAILED;

		return streamed ? streamed->Status() : track.Status();
	}

	double SoundSection::PositionMs()
	{
		const std::lock_guard<std::mutex> held(lock());

		if (streamed)
			return streamed->PositionMs();

		if (overlap)
			return 0.0;

		if (waiting_start_ms)
			return std::isfinite(*waiting_start_ms) ? *waiting_start_ms : 0.0;

		return track.PositionMs();
	}

	double SoundSection::LengthMs()
	{
		const std::lock_guard<std::mutex> held(lock());

		if (streamed)
			return streamed->LengthMs();

		const Sound *loaded = Loaded();
		return loaded ? static_cast<double>(loaded->Milliseconds()) : 0.0;
	}

	void Sound::PlayOneShot(const float volume, const float speed, const float pan)
	{
		// DirectXTK asks for the speed as a shift in octaves,
		// which is the same resampling the other way around:
		const float pitch = xxmi::core::speed_to_octaves(speed);

		// DirectXTK throws when it cannot get a voice:
		// a sound too many, not a reason to take the game down with us.
		try {
			effect->Play(volume, pitch, pan);
		} catch (const std::exception &e) {
			LogInfo("Sound: cannot play one shot: %s\n", e.what());
		}
	}

	bool Sound::InUse() const
	{
		return effect->IsInUse();
	}

	size_t Sound::Samples() const
	{
		return effect->GetSampleDuration();
	}

	size_t Sound::Milliseconds() const
	{
		return effect->GetSampleDurationMS();
	}

	const WAVEFORMATEX *Sound::Format() const
	{
		return effect->GetFormat();
	}

	bool Sound::FillSubmitBuffer(XAUDIO2_BUFFER *buffer, XAUDIO2_BUFFER_WMA *wma) const
	{
		return effect->FillSubmitBuffer(*buffer, *wma);
	}

	Track::~Track()
	{
		Stop();

		if (Live() && engine)
			engine->DestroyVoice(voice);
	}

	static DWORD sample_format_tag(const WAVEFORMATEX &format)
	{
		if (format.wFormatTag != WAVE_FORMAT_EXTENSIBLE)
			return format.wFormatTag;

		return reinterpret_cast<const WAVEFORMATEXTENSIBLE &>(format).SubFormat.Data1;
	}

	// The bytes of compressed samples cannot be filled in as silence.
	static bool can_start_behind_silence(const WAVEFORMATEX &format)
	{
		const DWORD tag = sample_format_tag(format);

		return tag == WAVE_FORMAT_PCM || tag == WAVE_FORMAT_IEEE_FLOAT;
	}

	// Returns the offset the track starts at, which is 0 when it falls outside the sound.
	static double apply_start_offset(XAUDIO2_BUFFER *buffer, Sound *sound, const uint32_t rate, const double start_ms)
	{
		if (start_ms == 0.0)
			return start_ms;

		UINT32 begin;

		// Outside the sound would be rejected by XAudio2,
		// so it reads as "from the start" instead:
		if (!xxmi::core::offset_to_sample(start_ms, rate, sound->Samples(), &begin)) {
			LogInfo("Sound: start offset %g ms is outside the sound, playing from the start\n", start_ms);
			return 0.0;
		}

		buffer->PlayBegin = begin;
		buffer->PlayLength = 0; // To the end

		return start_ms;
	}

	static bool submit_and_start(IXAudio2SourceVoice *voice, XAUDIO2_BUFFER *buffer, XAUDIO2_BUFFER_WMA *wma, const bool have_wma, const float volume, const float speed)
	{
		HRESULT hr = voice->SubmitSourceBuffer(buffer, have_wma ? wma : nullptr);
		if (FAILED(hr)) {
			LogInfo("Sound: cannot queue the sound: 0x%08x\n", static_cast<unsigned>(hr));
			return false;
		}

		voice->SetVolume(volume);
		// SamplesPlayed counts the buffer's own samples, not the mixer's,
		// so the position stays in the sound's own time whatever the speed:
		voice->SetFrequencyRatio(speed);

		hr = voice->Start(0);
		if (FAILED(hr)) {
			LogInfo("Sound: cannot start the voice: 0x%08x\n", static_cast<unsigned>(hr));
			return false;
		}

		return true;
	}

	bool Track::QueueSilence(const WAVEFORMATEX &format)
	{
		if (silence)
			silence->Restart(start_ms);
		else
			silence.emplace(start_ms, xxmi::core::SoundStreamFormat{
				.sample_rate = format.nSamplesPerSec,
				.channels = format.nChannels,
				.bits_per_sample = format.wBitsPerSample,
				.is_float = sample_format_tag(format) == WAVE_FORMAT_IEEE_FLOAT,
			});

		if (!silence->Frames())
			return true;

		// One buffer however long the silence is:
		// a stopped play keeps its buffers in the queue until the engine's next pass.
		const xxmi::core::LoopedSilence looped = silence->Looped();
		XAUDIO2_BUFFER buffer = {};
		buffer.AudioBytes = static_cast<UINT32>(looped.bytes);
		buffer.pAudioData = looped.samples;
		buffer.PlayBegin = looped.play_begin;
		buffer.PlayLength = looped.play_frames;
		buffer.LoopCount = looped.loop_count;

		const HRESULT hr = voice->SubmitSourceBuffer(&buffer);
		if (FAILED(hr))
			LogInfo("Sound: cannot queue the silence before the sound: 0x%08x\n", static_cast<unsigned>(hr));

		return SUCCEEDED(hr);
	}

	bool Track::Start(Sound *sound, bool loop, float volume, float speed, double start_ms)
	{
		XAUDIO2_BUFFER buffer = {};
		XAUDIO2_BUFFER_WMA wma = {};
		XAUDIO2_VOICE_STATE voice_state;

		if (!sound)
			return false;

		Stop();

		if (!engine)
			return false;

		if (!voice) {
			// Throws once the engine is out of instance voices:
			// a mod with too many sounds, not a reason to take the game down.
			try {
				engine->AllocateVoice(sound->Format(), DirectX::SoundEffectInstance_Default, false, &voice);
			} catch (const std::exception &e) {
				LogInfo("Sound: cannot allocate a voice: %s\n", e.what());
				return false;
			}

			if (!voice)
				return false;

			generation = engine_generation;
			rate = sound->Format()->nSamplesPerSec;
		}

		// A voice counts the samples it has played since it was created,
		// across stops and starts, so the position is measured from here:
		voice->GetState(&voice_state);
		samples_at_start = voice_state.SamplesPlayed;

		const bool have_wma = sound->FillSubmitBuffer(&buffer, &wma);
		buffer.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;

		// Where in the sound to begin, in samples:
		const bool behind_silence = start_ms < 0.0 && can_start_behind_silence(*sound->Format());
		this->start_ms = behind_silence ? start_ms : apply_start_offset(&buffer, sound, rate, start_ms);

		const xxmi::core::LoopRegion region = xxmi::core::usable_loop_region(
				{.begin = buffer.LoopBegin, .length = buffer.LoopLength}, loop, buffer.PlayBegin, sound->Samples());
		buffer.LoopBegin = region.begin;
		buffer.LoopLength = region.length;

		if ((behind_silence && !QueueSilence(*sound->Format()))
				|| !submit_and_start(voice, &buffer, &wma, have_wma, volume, speed)) {
			// Stop() would not flush a voice that never started,
			// and the queued buffers would play on the next Start():
			voice->FlushSourceBuffers();
			return false;
		}

		started = true;
		return true;
	}

	// A voice from before an engine reset belongs to an XAudio2 that is gone:
	// it must not be touched at all, not even to be destroyed.
	bool Track::Live() const
	{
		return voice && generation == engine_generation;
	}

	void Track::DropStale()
	{
		if (voice && !Live()) {
			voice = nullptr;
			started = false;
		}
	}

	void Track::Stop()
	{
		DropStale();

		if (!voice || !started)
			return;

		voice->Stop(0);
		voice->FlushSourceBuffers();
		started = false;
	}

	void Track::SetVolume(const float volume)
	{
		if (Live())
			voice->SetVolume(volume);
	}

	void Track::SetSpeed(const float speed)
	{
		if (Live())
			voice->SetFrequencyRatio(speed);
	}

	SoundStatus Track::Status() const
	{
		XAUDIO2_VOICE_STATE voice_state;

		if (!Live() || !started)
			return SoundStatus::STOPPED;

		voice->GetState(&voice_state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		return voice_state.BuffersQueued > 0 ? SoundStatus::PLAYING : SoundStatus::FINISHED;
	}

	double Track::PositionMs() const
	{
		XAUDIO2_VOICE_STATE voice_state;

		if (!Live() || !started || !rate)
			return 0.0;

		voice->GetState(&voice_state);

		if (start_ms < 0.0)
			return xxmi::core::silent_start_position_ms(start_ms, voice_state.SamplesPlayed - samples_at_start, silence->Frames(), rate);

		return xxmi::core::track_position_ms(start_ms, voice_state.SamplesPlayed, samples_at_start, rate);
	}
}
