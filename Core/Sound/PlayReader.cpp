#include "Core/Sound/PlayReader.h"
#include <algorithm>
#include <limits>
#include <stdexcept>
#include <utility>
#include "Core/Sound/Sound.h"

namespace xxmi::core {

namespace {

// Empty if the offset is known to lie outside the sound.
std::optional<uint32_t> start_frame(const SoundStream &stream, const double start_ms)
{
	const uint64_t known_frames = stream.TotalFrames().value_or(std::numeric_limits<uint32_t>::max());
	uint32_t frame;

	if (!offset_to_sample(start_ms, stream.Format().sample_rate, static_cast<size_t>(known_frames), &frame))
		return std::nullopt;

	return frame;
}

// Reaching the frame after it proves that a frame exists:
// the number in the header is only a promise, and may be missing.
uint64_t proof_of(const uint32_t frame)
{
	return uint64_t{frame} + 1;
}

}

PlayReader::PlayReader(std::unique_ptr<SoundStream> opened, const double wanted_ms, const bool loop) :
	stream(std::move(opened)),
	loop(loop)
{
	const uint32_t play_begin = SeekToStart(wanted_ms);

	if (loop)
		FindLoopRegion(play_begin);

	position = play_begin;
	pass_begin = play_begin;
}

bool PlayReader::PrepareStart(SoundStream &stream, const double start_ms)
{
	if (start_ms == 0.0)
		return true;

	const std::optional<uint32_t> frame = start_frame(stream, start_ms);
	return !frame || stream.PrepareSeek(proof_of(*frame));
}

const SoundStreamFormat &PlayReader::Format() const
{
	return stream->Format();
}

double PlayReader::StartMs() const
{
	return start_ms;
}

size_t PlayReader::Read(uint8_t *buffer, const size_t frames)
{
	const size_t frame_bytes = Format().BytesPerFrame();
	size_t done = 0;

	while (done < frames) {
		const size_t count = ReadPass(buffer + done * frame_bytes, frames - done);

		if (!count && !StartNextPass())
			break;

		done += count;
	}

	return done;
}

// Returns the frame the play begins at.
uint32_t PlayReader::SeekToStart(const double wanted_ms)
{
	if (wanted_ms == 0.0)
		return 0;

	const std::optional<uint32_t> frame = start_frame(*stream, wanted_ms);

	if (!frame)
		return 0;

	if (stream->SeekToFrame(proof_of(*frame)) && stream->SeekToFrame(*frame)) {
		start_ms = wanted_ms;
		return *frame;
	}

	RewindTo(0);
	return 0;
}

// The same region a sound in memory repeats, or the whole sound.
void PlayReader::FindLoopRegion(const uint32_t play_begin)
{
	const auto known_frames = static_cast<size_t>(stream->TotalFrames().value_or(0));
	const LoopRegion region = usable_loop_region(stream->FileLoopRegion(), loop, play_begin, known_frames);

	if (!region.length)
		return;

	loop_begin = region.begin;
	loop_end = uint64_t{region.begin} + region.length;
}

// Reads up to the end of the pass, and returns 0 once there.
size_t PlayReader::ReadPass(uint8_t *buffer, const size_t frames)
{
	const uint64_t left = loop_end ? *loop_end - position : frames;
	const size_t count = stream->Read(buffer, static_cast<size_t>(std::min<uint64_t>(frames, left)));

	position += count;

	return count;
}

// False at the end of the play.
bool PlayReader::StartNextPass()
{
	const bool pass_was_empty = position == pass_begin;

	if (!loop || pass_was_empty)
		return false;

	RewindTo(loop_begin);
	return true;
}

void PlayReader::RewindTo(const uint64_t frame)
{
	if (!stream->SeekToFrame(frame))
		throw std::runtime_error("its audio ends before the frame to play from");

	position = frame;
	pass_begin = frame;
}

}
