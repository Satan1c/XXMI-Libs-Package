#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>
#include "Core/Sound/ByteSource.h"
#include "ThirdPartyLibs/dr_libs/dr_mp3.h"

namespace xxmi::core {

constexpr const char *mp3_format_change =
	"its MP3 format changes part way, which cannot be streamed - convert it to one sample rate and channel count";

// Where the MP3 frames of a file are, one point per second, for dr_mp3 to seek with.
// It is built from the frame headers alone, a piece at a time, and may be shared by all plays of the file.
// PCM frames count the encoder delay, as they do in dr_mp3.
class Mp3SeekTable {
public:
	Mp3SeekTable(const drmp3 &opened, uint64_t file_size);

	// False if the opened file is not the one the table describes.
	[[nodiscard]] bool Fits(const drmp3 &opened, uint64_t file_size) const;

	// Reads about a megabyte at most, and returns false while there is more to read before Seek is quick.
	// Throws mp3_format_change if the format changes before the PCM frame, and whatever `bytes` throws.
	[[nodiscard]] bool ScanTowards(ByteSource &bytes, uint64_t pcm_frame);

	// How far the scan has come.
	[[nodiscard]] uint64_t ScannedFrames() const;

	// As drmp3_seek_to_pcm_frame, whose frames do not count the delay.
	[[nodiscard]] bool Seek(drmp3 &decoder, uint64_t frame);

private:
	struct Audio {
		uint64_t begin;
		uint64_t end;
		std::array<uint8_t, 4> first_header;
		int free_format_bytes;
		uint32_t sample_rate;
		uint32_t channels;

		bool operator==(const Audio &) const = default;
	};

	struct Mp3Frame {
		uint64_t offset; // Of the end of the frame before it, so any junk between them is included
		uint64_t index;
		uint64_t pcm_frame;
	};

	Audio audio;
	drmp3dec parser = {};
	std::vector<uint8_t> buffer;
	size_t consumed = 0;
	uint64_t read_offset;

	Mp3Frame next;
	uint64_t skipped_mp3_frames = 0;
	std::deque<Mp3Frame> recent; // The last one scanned and those a seek decodes before it
	std::vector<drmp3_seek_point> points;
	bool finished = false;
	bool format_changes = false;

	static Audio DescribeAudio(const drmp3 &opened, uint64_t file_size);

	[[nodiscard]] uint64_t Offset() const;
	void ScanStep(ByteSource &bytes);
	void FillBuffer(ByteSource &bytes);
	void AddMp3Frame(uint32_t pcm_frames);
	void AddPoint();
};

}
