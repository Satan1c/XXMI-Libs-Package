#include "Core/Sound/WavStream.h"
#include <algorithm>
#include <stdexcept>
#include <vector>
#include "Core/Sound/WavHeader.h"
#include "Core/Text.h"

namespace xxmi::core {

namespace {

// A crafted file could hold millions of empty chunks before its audio, each one a read.
constexpr size_t max_wav_chunks = 1000;

constexpr const char *convert_hint = " - convert it to 16-bit PCM";

struct WavData {
	uint64_t offset;
	uint64_t bytes; // No more than the file holds, whatever the header says
};

struct WavLayout {
	std::optional<WavFormat> format;
	std::optional<WavData> data;
};

void check_riff_header(ByteSource &bytes)
{
	std::vector<uint8_t> head(riff_header_size);
	head.resize(bytes.ReadAt(0, head.data(), head.size()));

	if (head.size() < riff_header_size)
		throw std::runtime_error("it is too short to hold a wav header");

	if (!IsRiffWave(head.data()))
		throw std::runtime_error("it is not a RIFF WAVE file" + narrow_low_bytes(DescribeDisguise(head)));
}

WavFormat read_fmt_chunk(ByteSource &bytes, const WavData &chunk)
{
	uint8_t content[extensible_fmt_size];
	const size_t wanted = static_cast<size_t>(std::min<uint64_t>(chunk.bytes, sizeof(content)));
	const size_t size = bytes.ReadAt(chunk.offset, content, wanted);

	if (size < min_fmt_chunk_size)
		throw std::runtime_error("its fmt chunk is cut short");

	const WavFormat format = ParseFmtChunk(content, size);

	if (format.format == format_extensible)
		throw std::runtime_error("its extensible fmt chunk is cut short or names no format");

	return format;
}

// The chunks can come in any order, with others in between.
WavLayout find_wav_chunks(ByteSource &bytes)
{
	WavLayout layout;
	uint64_t offset = riff_header_size;

	for (size_t chunks = 0; !layout.format || !layout.data; chunks++) {
		uint8_t header[wav_chunk_header_size];

		if (bytes.ReadAt(offset, header, sizeof(header)) < sizeof(header))
			break;

		if (chunks == max_wav_chunks)
			throw std::runtime_error("it has too many chunks before its audio");

		const uint32_t id = read32(header);
		const uint32_t size = read32(header + 4);

		offset += sizeof(header);
		const WavData content = {.offset = offset, .bytes = std::min<uint64_t>(size, bytes.Size() - offset)};

		if (id == fourcc('d', 'a', 't', 'a') && !layout.data)
			layout.data = content;

		if (id == fourcc('f', 'm', 't', ' ') && !layout.format)
			layout.format = read_fmt_chunk(bytes, content);

		offset += static_cast<uint64_t>(size) + (size & 1);
	}

	return layout;
}

std::string describe_codec(const uint16_t format)
{
	if (const wchar_t *name = WavFormatName(format))
		return "it holds " + narrow_low_bytes(name) + " data";

	return "its format tag is " + std::to_string(format);
}

bool has_streamable_bits(const WavFormat &format)
{
	if (format.format == format_ieee_float)
		return format.bits == 32;

	return format.bits == 8 || format.bits == 16 || format.bits == 24 || format.bits == 32;
}

void check_wav_format(const WavFormat &format)
{
	if (format.format != format_pcm && format.format != format_ieee_float)
		throw std::runtime_error(describe_codec(format.format) + ", which cannot be streamed" + convert_hint);

	if (!has_streamable_bits(format)) {
		throw std::runtime_error(describe_codec(format.format) + " of " + std::to_string(format.bits) +
			" bits, which cannot be streamed" + convert_hint);
	}

	if (!format.channels || !format.rate)
		throw std::runtime_error("its wav header has a bad channel count or sample rate");

	if (format.block_align != static_cast<uint32_t>(format.channels) * format.bits / 8)
		throw std::runtime_error("its wav header has a block size that does not match its channels and bits");
}

class WavStream final : public SoundStream {
public:
	WavStream(std::unique_ptr<ByteSource> source, const WavFormat &wav_format, const WavData &data) :
		bytes(std::move(source)),
		format{
			.sample_rate = wav_format.rate,
			.channels = wav_format.channels,
			.bits_per_sample = wav_format.bits,
			.is_float = wav_format.format == format_ieee_float,
		},
		data_offset(data.offset),
		total_frames(data.bytes / format.BytesPerFrame())
	{}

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
		return total_frames;
	}

	size_t Read(void *buffer, const size_t frames) override
	{
		const auto count = static_cast<size_t>(std::min<uint64_t>(frames, total_frames - position));
		const size_t frame_bytes = format.BytesPerFrame();

		bytes->ReadAt(data_offset + position * frame_bytes, buffer, count * frame_bytes);
		position += count;

		return count;
	}

	[[nodiscard]] bool SeekToFrame(const uint64_t frame) override
	{
		position = std::min(frame, total_frames);
		return frame <= total_frames;
	}

private:
	std::unique_ptr<ByteSource> bytes;
	SoundStreamFormat format;
	uint64_t data_offset;
	uint64_t total_frames;
	uint64_t position = 0;
};

}

std::unique_ptr<SoundStream> OpenWavStream(std::unique_ptr<ByteSource> bytes)
{
	check_riff_header(*bytes);
	const auto [format, data] = find_wav_chunks(*bytes);

	if (!format)
		throw std::runtime_error("it has no fmt chunk");

	if (!data)
		throw std::runtime_error("it has no data chunk");

	check_wav_format(*format);

	if (data->bytes < format->block_align)
		throw std::runtime_error("it holds no complete audio");

	return std::make_unique<WavStream>(std::move(bytes), *format, *data);
}

}
