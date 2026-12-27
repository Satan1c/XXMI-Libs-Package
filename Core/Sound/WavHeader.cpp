#include "Core/Sound/WavHeader.h"
#include <cstring>

namespace xxmi::core {

bool IsRiffWave(const uint8_t *bytes)
{
	return read32(bytes) == fourcc('R', 'I', 'F', 'F') && read32(bytes + 8) == fourcc('W', 'A', 'V', 'E');
}

WavFormat ParseFmtChunk(const uint8_t *chunk, const size_t size)
{
	WavFormat wav = {
		.format = read16(chunk),
		.channels = read16(chunk + 2),
		.rate = read32(chunk + 4),
		.block_align = read16(chunk + 12),
		.bits = read16(chunk + 14),
	};

	// An extensible header names its real format elsewhere:
	// the first field of the subformat GUID.
	if (wav.format == format_extensible && size >= extensible_fmt_size)
		wav.format = static_cast<uint16_t>(read32(chunk + 24));

	return wav;
}

// The formats likely to turn up in a file called .wav,
// of which DirectXTK takes PCM, IEEE float and MS ADPCM.
const wchar_t *WavFormatName(const uint16_t format)
{
	switch (format) {
		case format_pcm: return L"PCM";
		case format_ms_adpcm: return L"MS ADPCM";
		case format_ieee_float: return L"IEEE float";
		case 0x0006: return L"A-law";
		case 0x0007: return L"mu-law";
		case 0x0011: return L"IMA ADPCM";
		case 0x0055: return L"MP3";
		case 0x0161: return L"WMA";
		case 0x0162: return L"WMA Pro";
		case 0x2000: return L"AC-3";
		case 0x674f:
		case 0x6771: return L"Vorbis";
		case 0xf1ac: return L"FLAC";
	}

	return nullptr;
}

bool IsFormatDirectXTKTakes(const uint16_t format)
{
	return format == format_pcm || format == format_ms_adpcm || format == format_ieee_float;
}

bool LooksLikeMp3(const std::vector<uint8_t> &head)
{
	if (head.size() >= 3 && !memcmp(head.data(), "ID3", 3))
		return true;

	// An AAC frame has the same sync bits, but its layer is 0:
	return head.size() >= 2 && head[0] == 0xff && (head[1] & 0xe0) == 0xe0 && (head[1] & 0x06) != 0;
}

// A file named .wav that is something else is the usual reason,
// so say what it looks like rather than leaving the author to guess.
const wchar_t *DescribeDisguise(const std::vector<uint8_t> &head)
{
	if (LooksLikeMp3(head))
		return L", it looks like an MP3";

	if (head.size() >= 2 && head[0] == 0xff && (head[1] & 0xf6) == 0xf0)
		return L", it looks like an AAC";

	if (head.size() >= 4 && !memcmp(head.data(), "\x30\x26\xb2\x75", 4))
		return L", it looks like a WMA";

	if (head.size() >= 4 && !memcmp(head.data(), "OggS", 4))
		return L", it looks like an Ogg";

	if (head.size() >= 4 && !memcmp(head.data(), "fLaC", 4))
		return L", it looks like a FLAC";

	if (head.size() >= 12 && !memcmp(head.data() + 4, "ftyp", 4))
		return L", it looks like an MP4 or M4A";

	return L"";
}

}
