#include "Core/Sound/Sound.h"
#include <algorithm>
#include <cstring>
#include <cwctype>

namespace xxmi::core {

namespace {

constexpr size_t riff_header_size = 12; // "RIFF" <size> "WAVE"
constexpr size_t min_wav_size = 44;     // Header, fmt chunk and data chunk header

constexpr uint16_t format_pcm = 0x0001;
constexpr uint16_t format_ms_adpcm = 0x0002;
constexpr uint16_t format_ieee_float = 0x0003;
constexpr uint16_t format_extensible = 0xfffe;

uint16_t read16(const std::vector<uint8_t> &buf, const size_t pos)
{
	return static_cast<uint16_t>(buf[pos] | (buf[pos + 1] << 8));
}

uint32_t read32(const std::vector<uint8_t> &buf, const size_t pos)
{
	return static_cast<uint32_t>(buf[pos]) | (static_cast<uint32_t>(buf[pos + 1]) << 8) |
		(static_cast<uint32_t>(buf[pos + 2]) << 16) | (static_cast<uint32_t>(buf[pos + 3]) << 24);
}

constexpr uint32_t fourcc(const char a, const char b, const char c, const char d)
{
	return static_cast<uint32_t>(static_cast<uint8_t>(a)) | (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 8) |
		(static_cast<uint32_t>(static_cast<uint8_t>(c)) << 16) | (static_cast<uint32_t>(static_cast<uint8_t>(d)) << 24);
}

// As much of a wav header as judging the file needs.
struct WavHead {
	uint16_t format = 0;
	uint16_t channels = 0;
	uint16_t bits = 0;
	uint32_t rate = 0;
	bool fmt_chunk = false;
	bool data_chunk = false;
};

WavHead scan_wav_chunks(const std::vector<uint8_t> &head)
{
	WavHead wav;
	size_t pos = riff_header_size;

	while (pos + 8 <= head.size()) {
		const uint32_t id = read32(head, pos);
		const uint32_t size = read32(head, pos + 4);

		pos += 8;

		if (id == fourcc('d', 'a', 't', 'a'))
			wav.data_chunk = true;

		if (id == fourcc('f', 'm', 't', ' ') && pos + 16 <= head.size()) {
			wav.fmt_chunk = true;
			wav.format = read16(head, pos);
			wav.channels = read16(head, pos + 2);
			wav.rate = read32(head, pos + 4);
			wav.bits = read16(head, pos + 14);

			// An extensible header names its real format elsewhere:
			// the first field of the subformat GUID.
			if (wav.format == format_extensible && pos + 28 <= head.size())
				wav.format = static_cast<uint16_t>(read32(head, pos + 24));
		}

		// Widened first: a size of all ones would wrap the step to zero.
		pos += static_cast<size_t>(size) + (size & 1);
	}

	return wav;
}

// The formats likely to turn up in a file called .wav,
// of which DirectXTK takes PCM, IEEE float and MS ADPCM.
// nullptr for one not worth naming.
const wchar_t *format_name(const uint16_t format)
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

// A file named .wav that is something else is the usual reason,
// so say what it looks like rather than leaving the author to guess.
const wchar_t *disguise(const std::vector<uint8_t> &head)
{
	if (head.size() >= 3 && !memcmp(head.data(), "ID3", 3))
		return L", it looks like an MP3";

	if (head.size() >= 2 && head[0] == 0xff && (head[1] & 0xe0) == 0xe0)
		return L", it looks like an MP3";

	if (head.size() >= 4 && !memcmp(head.data(), "OggS", 4))
		return L", it looks like an Ogg";

	if (head.size() >= 4 && !memcmp(head.data(), "fLaC", 4))
		return L", it looks like a FLAC";

	if (head.size() >= 12 && !memcmp(head.data() + 4, "ftyp", 4))
		return L", it looks like an MP4 or M4A";

	return L"";
}

bool is_format_directxtk_takes(const uint16_t format)
{
	return format == format_pcm || format == format_ms_adpcm || format == format_ieee_float;
}

// In lower case with its dot, or empty for a file name without one.
std::wstring extension_of(const std::wstring &path)
{
	const size_t dot = path.find_last_of(L"./\\");

	if (dot == std::wstring::npos || path[dot] != L'.')
		return {};

	std::wstring extension = path.substr(dot);
	std::transform(extension.begin(), extension.end(), extension.begin(), ::towlower);

	return extension;
}

}

std::wstring DescribeWavProblem(const std::vector<uint8_t> &head)
{
	if (head.size() < min_wav_size)
		return L"it is too short to hold a wav header";

	if (read32(head, 0) != fourcc('R', 'I', 'F', 'F') || read32(head, 8) != fourcc('W', 'A', 'V', 'E'))
		return std::wstring(L"it is not a RIFF WAVE file") + disguise(head);

	auto [format, channels, bits, rate, fmt_chunk, data_chunk] = scan_wav_chunks(head);

	if (!fmt_chunk)
		return L"it has no fmt chunk";

	if (!data_chunk)
		return L"it has no data chunk";

	const wchar_t *name = format_name(format);

	// A supported format and a rejected file leaves the data itself:
	// truncated, or longer than the header says.
	if (is_format_directxtk_takes(format)) {
		return std::wstring(L"its header reads as ") + name + L", " + std::to_wstring(channels) +
			L" channels, " + std::to_wstring(bits) + L"-bit, " + std::to_wstring(rate) +
			L" Hz, so the file itself is damaged";
	}

	if (name)
		return std::wstring(L"it holds ") + name + L" data, which XAudio2 does not take - convert it to 16-bit PCM";

	return L"its format tag " + std::to_wstring(format) +
		L" is not one XAudio2 takes - convert it to 16-bit PCM";
}

SoundDecoder SoundDecoderFor(const std::wstring &path)
{
	const std::wstring extension = extension_of(path);

	if (extension == L".mp3")
		return SoundDecoder::MP3;

	if (extension == L".aac" || extension == L".m4a" || extension == L".wma")
		return SoundDecoder::MEDIA_FOUNDATION;

	return SoundDecoder::WAV;
}

}
