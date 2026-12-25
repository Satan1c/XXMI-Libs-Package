#include "Core/Sound/Sound.h"
#include <algorithm>
#include <cwctype>
#include "Core/Sound/WavHeader.h"

namespace xxmi::core {

namespace {

constexpr size_t min_wav_size = 44;     // Header, fmt chunk and data chunk header

// As much of a wav header as judging the file needs.
struct WavHead {
	WavFormat format;
	bool fmt_chunk = false;
	bool data_chunk = false;
};

WavHead scan_wav_chunks(const std::vector<uint8_t> &head)
{
	WavHead wav;
	size_t pos = riff_header_size;

	while (pos + wav_chunk_header_size <= head.size()) {
		const uint32_t id = read32(&head[pos]);
		const uint32_t size = read32(&head[pos + 4]);

		pos += wav_chunk_header_size;

		if (id == fourcc('d', 'a', 't', 'a'))
			wav.data_chunk = true;

		if (id == fourcc('f', 'm', 't', ' ') && pos + min_fmt_chunk_size <= head.size()) {
			wav.fmt_chunk = true;
			wav.format = ParseFmtChunk(&head[pos], head.size() - pos);
		}

		// Widened first: a size of all ones would wrap the step to zero.
		pos += static_cast<size_t>(size) + (size & 1);
	}

	return wav;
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

	if (!IsRiffWave(head.data()))
		return std::wstring(L"it is not a RIFF WAVE file") + DescribeDisguise(head);

	const auto [wav_format, fmt_chunk, data_chunk] = scan_wav_chunks(head);
	const auto [format, channels, rate, block_align, bits] = wav_format;

	if (!fmt_chunk)
		return L"it has no fmt chunk";

	if (!data_chunk)
		return L"it has no data chunk";

	const wchar_t *name = WavFormatName(format);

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
