#include "Core/Sound/Mp3SeekTable.h"
#include <algorithm>
#include <stdexcept>

namespace xxmi::core {

namespace {

constexpr uint64_t scan_step_bytes = 1024 * 1024;

// What dr_mp3 reads at once, and the least it decodes from before the end of the file.
constexpr size_t read_bytes = 65536;
constexpr size_t min_parse_bytes = 16384;

// A frame may take its data from the ones before it, so a seek decodes as many first as dr_mp3's own tables ask for.
constexpr size_t leading_mp3_frames = 16;

}

Mp3SeekTable::Mp3SeekTable(const drmp3 &opened, const uint64_t file_size) :
	audio(DescribeAudio(opened, file_size)),
	read_offset(audio.begin),
	next{.offset = audio.begin, .index = 0, .pcm_frame = 0}
{
	// As dr_mp3 starts from the beginning again: the known header finds the same first frame.
	std::ranges::copy(audio.first_header, parser.header);
	parser.free_format_bytes = audio.free_format_bytes;
}

bool Mp3SeekTable::Fits(const drmp3 &opened, const uint64_t file_size) const
{
	return DescribeAudio(opened, file_size) == audio;
}

bool Mp3SeekTable::ScanTowards(ByteSource &bytes, const uint64_t pcm_frame)
{
	const uint64_t step_end = Offset() + scan_step_bytes;

	while (!finished && ScannedFrames() <= pcm_frame && Offset() < step_end)
		ScanStep(bytes);

	if (ScannedFrames() > pcm_frame)
		return true;

	if (format_changes)
		throw std::runtime_error(mp3_format_change);

	return finished;
}

uint64_t Mp3SeekTable::ScannedFrames() const
{
	return next.pcm_frame;
}

bool Mp3SeekTable::Seek(drmp3 &decoder, const uint64_t frame)
{
	drmp3_bind_seek_table(&decoder, static_cast<drmp3_uint32>(points.size()), points.data());

	const bool reached = drmp3_seek_to_pcm_frame(&decoder, frame);

	// The points move in memory when the scan goes on.
	drmp3_bind_seek_table(&decoder, 0, nullptr);

	return reached;
}

Mp3SeekTable::Audio Mp3SeekTable::DescribeAudio(const drmp3 &opened, const uint64_t file_size)
{
	return {
		.begin = opened.streamStartOffset,
		.end = std::min<uint64_t>(opened.streamLength, file_size),
		.first_header = std::to_array(opened.firstHeader),
		.free_format_bytes = opened.firstFreeFormatBytes,
		.sample_rate = opened.sampleRate,
		.channels = opened.channels,
	};
}

uint64_t Mp3SeekTable::Offset() const
{
	return read_offset - (buffer.size() - consumed);
}

// Goes over one MP3 frame, or over junk.
void Mp3SeekTable::ScanStep(ByteSource &bytes)
{
	FillBuffer(bytes);

	// Without a place for the samples, it reads no more than the header.
	drmp3dec_frame_info info = {};
	const int available_bytes = static_cast<int>(buffer.size() - consumed);
	const int pcm_frames = drmp3dec_decode_frame(&parser, buffer.data() + consumed, available_bytes, nullptr, &info);

	consumed += static_cast<size_t>(info.frame_bytes);

	if (!pcm_frames) {
		skipped_mp3_frames += info.layer != 0;
		finished = !info.frame_bytes;
		return;
	}

	format_changes = static_cast<uint32_t>(info.sample_rate) != audio.sample_rate || static_cast<uint32_t>(info.channels) != audio.channels;
	finished = format_changes;

	if (!finished)
		AddMp3Frame(static_cast<uint32_t>(pcm_frames));
}

void Mp3SeekTable::FillBuffer(ByteSource &bytes)
{
	if (buffer.size() - consumed >= min_parse_bytes || read_offset >= audio.end)
		return;

	std::vector<uint8_t> chunk(static_cast<size_t>(std::min<uint64_t>(read_bytes, audio.end - read_offset)));
	chunk.resize(bytes.ReadAt(read_offset, chunk.data(), chunk.size()));

	buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(consumed));
	buffer.insert(buffer.end(), chunk.begin(), chunk.end());
	consumed = 0;
	read_offset += chunk.size();
}

void Mp3SeekTable::AddMp3Frame(const uint32_t pcm_frames)
{
	if (recent.size() > leading_mp3_frames)
		recent.pop_front();

	recent.push_back(next);

	if (next.pcm_frame >= (points.size() + 1) * uint64_t{audio.sample_rate})
		AddPoint();

	next = {
		.offset = Offset(),
		.index = next.index + 1 + skipped_mp3_frames,
		.pcm_frame = next.pcm_frame + pcm_frames,
	};
	skipped_mp3_frames = 0;
}

// The point is one PCM frame into the MP3 frame, so dr_mp3 has to decode that one to get there:
// it takes a seek to the very start of an MP3 frame for done, even if that lies in the padding.
void Mp3SeekTable::AddPoint()
{
	points.push_back({
		.seekPosInBytes = recent.front().offset,
		.pcmFrameIndex = next.pcm_frame + 1,
		.mp3FramesToDiscard = static_cast<drmp3_uint16>(next.index - recent.front().index),
		.pcmFramesToDiscard = 1,
	});
}

}
