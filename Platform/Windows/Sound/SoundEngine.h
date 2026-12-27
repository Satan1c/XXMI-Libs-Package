#pragma once

#include <string>
#include <memory>
#include <optional>
#include <Audio.h>
#include "Core/Sound/SilentStart.h"
#include "Core/Sound/Sound.h"
#include "Core/Sound/SoundLoader.h"
#include "Core/Sound/SoundStatus.h"
#include "Core/Sound/StreamedSound.h"
#include "Script/Commands/TargetSpecs.h"

namespace SoundEngine {

	// Why this file did not load, in words a mod author can act on.
	// DirectXTK reports its own reason through OutputDebugString only,
	// which a release build drops, so the file is read again here.
	// The other decoders give theirs in `reason`.
	std::wstring load_problem(const std::wstring &path, xxmi::core::SoundDecoder decoder, const char *reason);
}

// Sound playback for the command list, over DirectXTK's XAudio2 wrapper.
//
// Nothing here is created until an ini declares a sound:
// a mod that makes no sound pays for no audio device, no mixer and no thread.
// Once created the engine is held for the life of the process,
// since XAudio2 outlives the D3D11 device and has nothing to do with it.
//
// sound_engine_update() belongs once a frame, beside the input dispatch:
// it retires finished one-shots and notices the audio device being pulled out.
//
// A command list usually runs on the game's render thread, with the update,
// but a deferred context can run one from elsewhere,
// so one lock covers the engine and everything it holds.
// The free functions and SoundSection's methods take it,
// bar those marked as called with the lock held;
// Sound and Track never take it themselves.
//
// A sound that a command names is decoded as the ini is read.
// One that only a pool can reach is decoded by its first play, on a thread of its own, see DecodeThread.h:
// that play starts in the first sound_engine_update() after the thread is done.
//
// A sound with `stream` set is read and released by a thread of its own, see StreamThread.h.
// Its play keeps a reference to the XAudio2 it started on:
// an engine reset drops only the engine's reference, so no voice is destroyed under that thread.
namespace SoundEngine {

	static_assert(xxmi::core::sound_volume_range.high == XAUDIO2_MAX_VOLUME_LEVEL);

	// A sound file in memory, held once per path however many ini sections name it.
	class Sound {
	public:
		explicit Sound(std::unique_ptr<DirectX::SoundEffect> effect) : effect(std::move(effect)) {}

		// Fire and forget, for a hit or a click: the engine owns the voice,
		// recycles it when the sound ends, and lets several overlap.
		void PlayOneShot(float volume, float speed, float pan);

		// Whether any play of this sound is still sounding.
		// It is all there is to ask of a one shot:
		// the engine owns those voices, and keeps only this count per sound.
		bool InUse() const;

		size_t Samples() const;      // Length in samples
		size_t Milliseconds() const; // Length in ms

		const WAVEFORMATEX *Format() const;
		// What SubmitSourceBuffer() needs, to play this sound on another voice:
		bool FillSubmitBuffer(XAUDIO2_BUFFER *buffer, XAUDIO2_BUFFER_WMA *wma) const;

	private:
		std::unique_ptr<DirectX::SoundEffect> effect;
	};

	// A sound playing on a voice of its own, which is what a music track needs:
	// it can be stopped and, the point of it, asked where it is.
	// DirectXTK's SoundEffectInstance reports no position,
	// so the voice is allocated from the engine and driven here,
	// where XAudio2's own sample counter is reachable.
	class Track {
	public:
		~Track();

		// start_ms is where in the sound to begin,
		// which is what `play = SoundFoo, 500` asks for.
		// A negative one, down to -max_silence_ms, plays that much silence first:
		// only a wav that stores its samples compressed has to do without.
		// A looping track plays the first pass from there,
		// and then repeats the file's own loop region,
		// or the whole sound if it has none or the offset is past it.
		bool Start(Sound *sound, bool loop, float volume, float speed, double start_ms);
		void Stop();

		// Of what is playing now. Start() sets both again.
		void SetVolume(float volume);
		void SetSpeed(float speed);

		// Never LOADING, and never FAILED: only the section knows of a start that failed.
		xxmi::core::SoundStatus Status() const;

		// Where the track is in the sound,
		// counted from the samples XAudio2 has played:
		// the clock to place notes against, not a frame counter.
		// Includes whatever offset it was started at,
		// and keeps counting past the length of a looping sound.
		double PositionMs() const;

	private:
		IXAudio2SourceVoice *voice = nullptr;
		// The engine generation the voice was made in:
		// it is dead once an engine reset has bumped the count past it.
		uint32_t generation = 0;
		uint32_t rate = 0;
		// SamplesPlayed counts from when the voice was created, across stops,
		// so a position is measured from where the last Start() began:
		uint64_t samples_at_start = 0;
		double start_ms = 0.0;
		// Made by the first play with a negative start, and kept until the voice is gone.
		std::optional<xxmi::core::SilentStart> silence;
		bool started = false;

		bool QueueSilence(const WAVEFORMATEX &format);
		bool Live() const;
		void DropStale();
	};

	// A [Sound*] section: the file it names, and how the ini wants it played.
	class SoundSection : public xxmi::BackendObject {
	public:
		SoundSection(const std::wstring &name, const std::wstring &path,
				float volume, float speed, bool loop, bool overlap);

		// play = SoundFoo, or play = SoundFoo, <ms>
		void Play(double start_ms);
		void Stop();

		bool Playing();
		xxmi::core::SoundStatus Status();
		double PositionMs();
		double LengthMs();

		float Speed() const;
		float Volume() const;

		// For what is playing now and every later play, with a value inside its range.
		// Plays that overlap belong to the engine and keep the values they started with.
		void SetSpeed(float speed);
		void SetVolume(float volume);

		// Nothing changes this once the section is declared, so it needs no lock:
		bool Overlaps() const { return overlap; }

		// Loads the file up front, so that no play has to wait for it.
		// Called for each command that names the sound, as the ini is read.
		void Preload();

		// Reports a file that will not load, without decoding it.
		// Called with the lock held.
		void CheckUndecoded();

		// Starts the play that waited, if the file is decoded by now.
		// Called with the lock held.
		void StartWaiting();

		// Takes the file Declare() opened for a section that streams.
		// nullptr if that failed, which makes the section silent.
		// Called with the lock held.
		void PreloadStream(std::unique_ptr<xxmi::core::StreamedSound> opened);

		// Stops the play if it is streamed. Called with the lock held.
		void StopStream();

	private:
		std::wstring name;
		std::wstring path;
		std::wstring path_key; // Of the decoded sounds. Made once: an ini can ask for the status every frame.
		float volume;
		// A multiplier on the sound's own rate,
		// so it is a pitch shift as much as a tempo change:
		// one voice resampling one buffer is all XAudio2 gives us.
		float speed;
		bool loop;
		// true: every play starts a voice of its own,
		// so hits can overlap, but none of them can be stopped or placed;
		// false: one voice, restarted by each play, which a music track needs.
		bool overlap;

		Sound *sound = nullptr;
		bool load_failed = false;
		bool start_failed = false; // Whether the last play did not start
		// The start of the play that waits for the file to be decoded.
		// The newest replaces the one before, also when plays overlap: they would all start at once.
		std::optional<double> waiting_start_ms;
		Track track; // Unused while overlap is set
		std::unique_ptr<xxmi::core::StreamedSound> streamed; // Takes the place of sound and track

		// nullptr until the file is decoded, whichever section asked for that,
		// and for good if it would not load: such a section plays silently.
		Sound *Loaded();

		void StartLoaded(Sound *loaded, double start_ms);
		void StartOnceDecoded(double start_ms);
		bool StartStream(double start_ms);
	};

	// Called as the ini is read.
	// The handle is what a play or stop command holds,
	// so that running one is not a name lookup.
	SoundSection *Declare(const std::wstring &name, const std::wstring &path,
			float volume, float speed, bool loop, bool overlap, bool stream);
	SoundSection *Find(const std::wstring &name);
	// Drops every declaration on an ini reload. Sounds already playing stop,
	// since the sections they belong to are about to be replaced.
	void forget_sounds();
	// Called once every command is read, so that only the sounds none of them names are left to check.
	void check_undecoded_sounds();

	void sound_engine_update();

	// Whether anything has asked for sound yet, for the log and the overlay:
	bool Started();
}
