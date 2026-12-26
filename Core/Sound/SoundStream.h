#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "Core/Sound/Sound.h"

namespace xxmi::core {

class Mp3SeekTable;

// The interleaved samples a stream returns, of which 8-bit ones are unsigned.
struct SoundStreamFormat {
	uint32_t sample_rate;
	uint16_t channels;
	uint16_t bits_per_sample;
	bool is_float;

	[[nodiscard]] uint32_t BytesPerFrame() const
	{
		return static_cast<uint32_t>(channels) * bits_per_sample / 8;
	}

	bool operator==(const SoundStreamFormat &) const = default;
};

// A sound file read in pieces.
// A frame is one sample of every channel, and frame 0 is the first one after any encoder delay.
// Every call that reads the file throws a std::exception if that fails, or if the audio format changes part way.
// The text says why, and the stream is of no use afterwards.
// Damaged or incomplete MP3 frames mostly play as silence and keep their time, and are not reported.
class SoundStream {
public:
	virtual ~SoundStream() = default;

	[[nodiscard]] virtual const SoundStreamFormat &Format() const = 0;

	// Empty if the header gives no number or the number does not fit the file.
	// The header's own number can be too large or too small; CountTotalFrames gives the real one.
	[[nodiscard]] virtual std::optional<uint64_t> TotalFrames() const = 0;

	// Scans an MP3 to its real end, whatever its header says, and keeps the position.
	// TotalFrames returns the same number from then on.
	virtual uint64_t CountTotalFrames() = 0;

	// Returns fewer frames than asked only at the end of the sound, and 0 once there.
	virtual size_t Read(void *buffer, size_t frames) = 0;

	// The next Read starts at exactly this frame.
	// False if the sound ends before it, which leaves the stream at the end.
	[[nodiscard]] virtual bool SeekToFrame(uint64_t frame) = 0;

	// Does a short piece of the reading a seek to this frame needs, and returns false while some is left.
	// SeekToFrame does all that is left at once.
	[[nodiscard]] virtual bool PrepareSeek(uint64_t)
	{
		return true;
	}

	// What an MP3 has learned about where its frames are, or nullptr for a file that needs no table.
	[[nodiscard]] virtual std::shared_ptr<Mp3SeekTable> SeekTable() const
	{
		return nullptr;
	}

	// Goes on with the table of another stream of the same file, on the same thread.
	// Ignores nullptr and the table of another file.
	virtual void ShareSeekTable(std::shared_ptr<Mp3SeekTable>) {}

	// The part the file asks a looping play to repeat, or a length of 0 if it names none.
	// Only a wav can, and its chunk may lie behind the audio, so opening does not look for it.
	virtual LoopRegion FileLoopRegion()
	{
		return {};
	}
};

// Ends the reason a file of another format gives.
constexpr const char *convert_to_streamed_hint = " - convert it to MP3 or WAV";

// Picks the reader by the extension, and reads no more than the front of the file and any tags at its end.
// Throws a std::exception whose text says why, in words a mod author can act on.
std::unique_ptr<SoundStream> OpenSoundStream(const std::wstring &path);

}
