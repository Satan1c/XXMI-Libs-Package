#include "Core/Sound/Mp3Stream.h"
#include <algorithm>
#include <exception>
#include <limits>
#include <stdexcept>
#include <vector>
#include "Core/Sound/Mp3SeekTable.h"
#include "Core/Sound/WavHeader.h"
#include "Core/Text.h"
#include "ThirdPartyLibs/dr_libs/dr_mp3.h"

namespace xxmi::core {

namespace {

// 384 is the shortest MPEG audio frame, a Layer I one:
// a read ends within one newly decoded frame, so a format change is seen.
constexpr size_t mp3_chunk_frames = 384;
constexpr uint32_t mp3_max_channels = 2;

// dr_mp3 looks for a first frame until the file ends, however large it is.
constexpr uint64_t max_open_bytes = 1024 * 1024;
constexpr uint64_t no_read_limit = std::numeric_limits<uint64_t>::max();

// What dr_mp3 reads from.
// It takes a failed read for the end of the file and is no code to throw through,
// so the failure is kept here and thrown once dr_mp3 has returned.
struct Mp3Input {
	std::unique_ptr<ByteSource> bytes;
	uint64_t cursor = 0;
	uint64_t readable_bytes = max_open_bytes;
	std::exception_ptr failure;

	void ThrowFailure() const
	{
		if (failure)
			std::rethrow_exception(failure);
	}
};

size_t read_input(void *user_data, void *buffer, const size_t bytes)
{
	auto &input = *static_cast<Mp3Input *>(user_data);

	if (input.failure || !input.readable_bytes)
		return 0;

	try {
		const size_t count = input.bytes->ReadAt(input.cursor, buffer, bytes);

		input.cursor += count;
		input.readable_bytes -= std::min<uint64_t>(count, input.readable_bytes);

		return count;
	} catch (...) {
		input.failure = std::current_exception();
		return 0;
	}
}

drmp3_bool32 seek_input(void *user_data, const int offset, const drmp3_seek_origin origin)
{
	auto &input = *static_cast<Mp3Input *>(user_data);
	const auto size = static_cast<int64_t>(input.bytes->Size());
	int64_t target = offset;

	if (origin == DRMP3_SEEK_CUR)
		target += static_cast<int64_t>(input.cursor);

	if (origin == DRMP3_SEEK_END)
		target += size;

	if (target < 0 || target > size)
		return DRMP3_FALSE;

	input.cursor = static_cast<uint64_t>(target);
	return DRMP3_TRUE;
}

drmp3_bool32 tell_input(void *user_data, drmp3_int64 *cursor)
{
	*cursor = static_cast<drmp3_int64>(static_cast<Mp3Input *>(user_data)->cursor);
	return DRMP3_TRUE;
}

struct Mp3DecoderDeleter {
	void operator()(drmp3 *decoder) const
	{
		drmp3_uninit(decoder);
		delete decoder;
	}
};

using Mp3Decoder = std::unique_ptr<drmp3, Mp3DecoderDeleter>;

// What a file named .mp3 is instead, if that can be told, and what to do about it.
// Nothing for an empty or damaged MP3, which converting would not repair.
std::string describe_other_format(ByteSource &bytes)
{
	std::vector<uint8_t> head(riff_header_size);
	head.resize(bytes.ReadAt(0, head.data(), head.size()));

	if (head.empty() || LooksLikeMp3(head))
		return "";

	return narrow_low_bytes(DescribeDisguise(head)) + convert_to_streamed_hint;
}

Mp3Decoder open_mp3_decoder(Mp3Input &input)
{
	auto decoder = std::make_unique<drmp3>();

	if (!drmp3_init(decoder.get(), read_input, seek_input, tell_input, nullptr, &input, nullptr)) {
		input.ThrowFailure();

		const std::string problem = input.readable_bytes ? "it holds no MP3 audio" : "it holds no MP3 audio in its first megabyte";
		throw std::runtime_error(problem + describe_other_format(*input.bytes));
	}

	return Mp3Decoder(decoder.release());
}

// dr_mp3 keeps the first frame's format and does not convert a later one,
// and only these fields, which each decoded frame sets, show the difference.
void check_mp3_frame_format(const drmp3 &decoder)
{
	if (decoder.mp3FrameChannels != decoder.channels || decoder.mp3FrameSampleRate != decoder.sampleRate)
		throw std::runtime_error(mp3_format_change);
}

uint64_t with_delay(const drmp3 &decoder, const uint64_t frames)
{
	return frames + std::min<uint64_t>(decoder.delayInPCMFrames, std::numeric_limits<uint64_t>::max() - frames);
}

uint64_t without_delay(const drmp3 &decoder, const uint64_t frames)
{
	return frames - std::min<uint64_t>(frames, decoder.delayInPCMFrames);
}

uint64_t without_delay_and_padding(const drmp3 &decoder, const uint64_t frames)
{
	return without_delay(decoder, frames - std::min<uint64_t>(frames, decoder.paddingInPCMFrames));
}

// Empty if the file has no tag, or one that cannot be right.
std::optional<uint64_t> total_from_tag(const drmp3 &decoder)
{
	if (decoder.totalPCMFrameCount == DRMP3_UINT64_MAX || decoder.totalPCMFrameCount <= decoder.paddingInPCMFrames)
		return std::nullopt;

	return without_delay_and_padding(decoder, decoder.totalPCMFrameCount);
}

class Mp3Stream final : public SoundStream {
public:
	explicit Mp3Stream(std::unique_ptr<ByteSource> bytes) :
		input{.bytes = std::move(bytes)},
		decoder(open_mp3_decoder(input)),
		seek_table(std::make_shared<Mp3SeekTable>(*decoder, input.bytes->Size()))
	{
		if (!decoder->channels || decoder->channels > mp3_max_channels || !decoder->sampleRate)
			throw std::runtime_error("its MP3 header has a bad channel count or sample rate");

		format = {
			.sample_rate = decoder->sampleRate,
			.channels = static_cast<uint16_t>(decoder->channels),
			.bits_per_sample = 16,
			.is_float = false,
		};

		CheckFirstFrame();
		input.readable_bytes = no_read_limit;
		total_frames = total_from_tag(*decoder);
	}

	[[nodiscard]] const SoundStreamFormat &Format() const override
	{
		return format;
	}

	[[nodiscard]] std::optional<uint64_t> TotalFrames() const override
	{
		return total_frames;
	}

	uint64_t CountTotalFrames() override
	{
		const uint64_t position = without_delay(*decoder, decoder->currentPCMFrame);

		total_frames = without_delay(*decoder, CountDecodedFrames());

		if (!SeekToFrame(position))
			throw std::runtime_error("its position could not be restored");

		return *total_frames;
	}

	size_t Read(void *buffer, const size_t frames) override
	{
		auto *samples = static_cast<drmp3_int16 *>(buffer);
		size_t done = 0;

		while (done < frames) {
			const size_t wanted = std::min(frames - done, mp3_chunk_frames);
			const auto count = static_cast<size_t>(drmp3_read_pcm_frames_s16(decoder.get(), wanted, samples + done * format.channels));

			input.ThrowFailure();
			check_mp3_frame_format(*decoder);

			if (!count)
				break;

			done += count;
		}

		ScanWhatPlayed();

		return done;
	}

	[[nodiscard]] bool PrepareSeek(const uint64_t frame) override
	{
		return !frame || ScanTowards(with_delay(*decoder, frame));
	}

	[[nodiscard]] bool SeekToFrame(const uint64_t frame) override
	{
		while (!PrepareSeek(frame)) {}

		const bool reached = seek_table->Seek(*decoder, frame);

		input.ThrowFailure();
		check_mp3_frame_format(*decoder);

		return reached;
	}

	[[nodiscard]] std::shared_ptr<Mp3SeekTable> SeekTable() const override
	{
		return seek_table;
	}

	void ShareSeekTable(std::shared_ptr<Mp3SeekTable> shared) override
	{
		if (shared && shared->Fits(*decoder, input.bytes->Size()))
			seek_table = std::move(shared);
	}

private:
	// dr_mp3 opens a file with nothing after its tag frame,
	// and one whose tag frame has another format than the audio.
	void CheckFirstFrame()
	{
		drmp3_int16 samples[mp3_max_channels];

		if (!Read(samples, 1) || !SeekToFrame(0))
			throw std::runtime_error("it holds no complete audio");
	}

	// Counts the delay too, but not the padding that reading leaves out, and leaves the stream at frame 0:
	// dr_mp3 returns to where it was, which without a seek table means decoding everything before that.
	uint64_t CountDecodedFrames()
	{
		drmp3_uint64 mp3_frames = 0;
		drmp3_uint64 pcm_frames = 0;
		const bool counted = SeekToFrame(0) && drmp3_get_mp3_and_pcm_frame_count(decoder.get(), &mp3_frames, &pcm_frames);

		input.ThrowFailure();

		if (!counted)
			throw std::runtime_error("its MP3 frames could not be counted");

		return pcm_frames;
	}

	// A second at a time, which also keeps opening from reading more than the front.
	void ScanWhatPlayed()
	{
		if (decoder->currentPCMFrame >= seek_table->ScannedFrames() + decoder->sampleRate)
			(void)ScanTowards(decoder->currentPCMFrame);
	}

	bool ScanTowards(const uint64_t pcm_frame)
	{
		try {
			return seek_table->ScanTowards(*input.bytes, pcm_frame);
		} catch (...) {
			// Every later call has to fail too.
			input.failure = std::current_exception();
			throw;
		}
	}

	Mp3Input input;
	Mp3Decoder decoder;
	SoundStreamFormat format = {};
	std::optional<uint64_t> total_frames;
	std::shared_ptr<Mp3SeekTable> seek_table;
};

}

std::unique_ptr<SoundStream> OpenMp3Stream(std::unique_ptr<ByteSource> bytes)
{
	return std::make_unique<Mp3Stream>(std::move(bytes));
}

}
