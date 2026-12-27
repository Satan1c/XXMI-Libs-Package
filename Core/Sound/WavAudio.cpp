#include "Core/Sound/WavAudio.h"
#include <algorithm>
#include <optional>
#include <stdexcept>
#include "Core/Sound/WavHeader.h"

namespace xxmi::core {

namespace {

constexpr size_t format_ex_size = 18; // A WAVEFORMATEX, whose last field is the size of what follows it

std::optional<WavChunk> find_chunk(ByteSource &bytes, const uint32_t id)
{
	WavChunkReader reader(bytes);

	for (size_t chunks = 0; chunks < max_wav_chunks; chunks++) {
		const std::optional<WavChunk> chunk = reader.Next();

		if (!chunk || chunk->id == id)
			return chunk;
	}

	return std::nullopt;
}

void check_riff_header(ByteSource &bytes)
{
	uint8_t header[riff_header_size];

	if (bytes.ReadAt(0, header, sizeof(header)) < sizeof(header) || !IsRiffWave(header))
		throw std::runtime_error("no RIFF WAVE header");
}

// What has to follow the size field of a WAVEFORMATEX, which XAudio2 reads without a check of its own.
size_t min_format_extension(const uint16_t tag)
{
	switch (tag) {
		case format_extensible: return 22;
		case format_ms_adpcm: return 32;
		default: return 0;
	}
}

void check_format_extension(const uint8_t *content, const WavChunk &chunk)
{
	const size_t required = min_format_extension(read16(content));

	if (!required)
		return;

	const size_t extension = chunk.bytes < format_ex_size ? 0 : read16(content + format_ex_size - 2);

	if (extension < required || format_ex_size + extension > chunk.bytes)
		throw std::runtime_error("an incomplete fmt chunk");
}

void check_format(ByteSource &bytes, const WavChunk &chunk)
{
	uint8_t content[extensible_fmt_size] = {};
	const auto size = static_cast<size_t>(std::min<uint64_t>(chunk.bytes, sizeof(content)));

	bytes.ReadAt(chunk.offset, content, size);
	check_format_extension(content, chunk);

	const WavFormat format = ParseFmtChunk(content, size);

	if (!IsFormatDirectXTKTakes(format.format))
		throw std::runtime_error("a format XAudio2 does not take");

	if (!format.channels || !format.rate || !format.block_align || !format.bits)
		throw std::runtime_error("a fmt chunk with a zero in it");
}

}

WavAudio FindWavAudio(ByteSource &bytes)
{
	check_riff_header(bytes);

	const std::optional<WavChunk> format = find_chunk(bytes, fourcc('f', 'm', 't', ' '));
	if (!format || format->bytes < min_fmt_chunk_size || format->bytes < format->claimed_bytes)
		throw std::runtime_error("no complete fmt chunk");

	check_format(bytes, *format);

	const std::optional<WavChunk> samples = find_chunk(bytes, fourcc('d', 'a', 't', 'a'));
	if (!samples || !samples->bytes || samples->bytes < samples->claimed_bytes)
		throw std::runtime_error("no complete data chunk");

	return {.format = *format, .samples = *samples};
}

}
