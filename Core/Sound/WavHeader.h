#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace xxmi::core {

constexpr size_t riff_header_size = 12;      // "RIFF" <size> "WAVE"
constexpr size_t wav_chunk_header_size = 8;  // <id> <size>
constexpr size_t min_fmt_chunk_size = 16;
constexpr size_t extensible_fmt_size = 28;   // Up to the format in the subformat GUID

constexpr uint16_t format_pcm = 0x0001;
constexpr uint16_t format_ms_adpcm = 0x0002;
constexpr uint16_t format_ieee_float = 0x0003;
constexpr uint16_t format_extensible = 0xfffe;

inline uint16_t read16(const uint8_t *bytes)
{
	return static_cast<uint16_t>(bytes[0] | (bytes[1] << 8));
}

inline uint32_t read32(const uint8_t *bytes)
{
	return static_cast<uint32_t>(bytes[0]) | (static_cast<uint32_t>(bytes[1]) << 8) |
		(static_cast<uint32_t>(bytes[2]) << 16) | (static_cast<uint32_t>(bytes[3]) << 24);
}

constexpr uint32_t fourcc(const char a, const char b, const char c, const char d)
{
	return static_cast<uint32_t>(static_cast<uint8_t>(a)) | (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
		(static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

struct WavFormat {
	uint16_t format = 0;
	uint16_t channels = 0;
	uint32_t rate = 0;
	uint16_t block_align = 0;
	uint16_t bits = 0;
};

// `bytes` holds at least riff_header_size.
bool IsRiffWave(const uint8_t *bytes);

// `chunk` is the content of a fmt chunk and holds at least min_fmt_chunk_size.
// An extensible one shorter than extensible_fmt_size keeps the format tag format_extensible.
WavFormat ParseFmtChunk(const uint8_t *chunk, size_t size);

// nullptr for a format not worth naming.
const wchar_t *WavFormatName(uint16_t format);

bool IsFormatDirectXTKTakes(uint16_t format);

// Whether it starts with an ID3v2 tag or an MP3 frame.
bool LooksLikeMp3(const std::vector<uint8_t> &head);

// What a file that is no wav looks like, as the end of a sentence, or empty.
const wchar_t *DescribeDisguise(const std::vector<uint8_t> &head);

}
