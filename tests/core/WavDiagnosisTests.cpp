// tests/core/WavDiagnosisTests.cpp
#include "Core/Sound/Sound.h"
#include "tests/test_support.h"


using namespace xxmi::core;

using Bytes = std::vector<uint8_t>;

static void put16(Bytes &bytes, const uint16_t value)
{
	bytes.push_back(static_cast<uint8_t>(value));
	bytes.push_back(static_cast<uint8_t>(value >> 8));
}

static void put32(Bytes &bytes, const uint32_t value)
{
	put16(bytes, static_cast<uint16_t>(value));
	put16(bytes, static_cast<uint16_t>(value >> 16));
}

static void put_tag(Bytes &bytes, const char *tag)
{
	bytes.insert(bytes.end(), tag, tag + 4);
}

static Bytes make_wav(const uint16_t format, const bool fmt_chunk = true, const bool data_chunk = true)
{
	Bytes bytes;

	put_tag(bytes, "RIFF");
	put32(bytes, 0);
	put_tag(bytes, "WAVE");

	if (fmt_chunk) {
		put_tag(bytes, "fmt ");
		put32(bytes, 16);
		put16(bytes, format);
		put16(bytes, 2);     // Channels
		put32(bytes, 44100); // Rate
		put32(bytes, 176400);
		put16(bytes, 4);
		put16(bytes, 16);    // Bits
	}

	if (data_chunk) {
		put_tag(bytes, "data");
		put32(bytes, 4);
		put32(bytes, 0);
	}

	return bytes;
}

static Bytes padded(Bytes bytes)
{
	bytes.resize(64, 0);
	return bytes;
}

static void test_too_short()
{
	EXPECT_TRUE(DescribeWavProblem(Bytes()) == L"it is too short to hold a wav header");
	EXPECT_TRUE(DescribeWavProblem(Bytes(43, 0)) == L"it is too short to hold a wav header");
}

static void test_disguised_files()
{
	const Bytes mp3 = padded({'I', 'D', '3'});
	EXPECT_TRUE(DescribeWavProblem(mp3) == L"it is not a RIFF WAVE file, it looks like an MP3");

	const Bytes mp3_frame = padded({0xff, 0xfb});
	EXPECT_TRUE(DescribeWavProblem(mp3_frame) == L"it is not a RIFF WAVE file, it looks like an MP3");

	const Bytes aac_frame = padded({0xff, 0xf1});
	EXPECT_TRUE(DescribeWavProblem(aac_frame) == L"it is not a RIFF WAVE file, it looks like an AAC");

	const Bytes wma = padded({0x30, 0x26, 0xb2, 0x75});
	EXPECT_TRUE(DescribeWavProblem(wma) == L"it is not a RIFF WAVE file, it looks like a WMA");

	const Bytes ogg = padded({'O', 'g', 'g', 'S'});
	EXPECT_TRUE(DescribeWavProblem(ogg) == L"it is not a RIFF WAVE file, it looks like an Ogg");

	const Bytes flac = padded({'f', 'L', 'a', 'C'});
	EXPECT_TRUE(DescribeWavProblem(flac) == L"it is not a RIFF WAVE file, it looks like a FLAC");

	const Bytes mp4 = padded({0, 0, 0, 0x20, 'f', 't', 'y', 'p'});
	EXPECT_TRUE(DescribeWavProblem(mp4) == L"it is not a RIFF WAVE file, it looks like an MP4 or M4A");

	EXPECT_TRUE(DescribeWavProblem(Bytes(64, 0)) == L"it is not a RIFF WAVE file");
}

static void test_missing_chunks()
{
	EXPECT_TRUE(DescribeWavProblem(padded(make_wav(1, false, true))) == L"it has no fmt chunk");
	EXPECT_TRUE(DescribeWavProblem(padded(make_wav(1, true, false))) == L"it has no data chunk");
}

static void test_supported_format_means_damaged_data()
{
	EXPECT_TRUE(DescribeWavProblem(make_wav(1)) ==
		L"its header reads as PCM, 2 channels, 16-bit, 44100 Hz, so the file itself is damaged");
	EXPECT_TRUE(DescribeWavProblem(make_wav(3)) ==
		L"its header reads as IEEE float, 2 channels, 16-bit, 44100 Hz, so the file itself is damaged");
}

static void test_unsupported_formats()
{
	EXPECT_TRUE(DescribeWavProblem(make_wav(0x0055)) ==
		L"it holds MP3 data, which XAudio2 does not take - convert it to 16-bit PCM");
	EXPECT_TRUE(DescribeWavProblem(make_wav(0x0011)) ==
		L"it holds IMA ADPCM data, which XAudio2 does not take - convert it to 16-bit PCM");
	EXPECT_TRUE(DescribeWavProblem(make_wav(0x1234)) ==
		L"its format tag 4660 is not one XAudio2 takes - convert it to 16-bit PCM");
}

static void test_extensible_names_its_real_format()
{
	Bytes bytes;

	put_tag(bytes, "RIFF");
	put32(bytes, 0);
	put_tag(bytes, "WAVE");
	put_tag(bytes, "fmt ");
	put32(bytes, 40);
	put16(bytes, 0xfffe);
	put16(bytes, 2);
	put32(bytes, 48000);
	put32(bytes, 0);
	put16(bytes, 0);
	put16(bytes, 24);
	put16(bytes, 22); // Extension size
	put16(bytes, 24); // Valid bits
	put32(bytes, 3);  // Channel mask
	put16(bytes, 0x0055); // Subformat GUID starts with the real format tag
	bytes.resize(bytes.size() + 14, 0);
	put_tag(bytes, "data");
	put32(bytes, 0);

	EXPECT_TRUE(DescribeWavProblem(bytes) ==
		L"it holds MP3 data, which XAudio2 does not take - convert it to 16-bit PCM");
}

static void test_hostile_chunk_sizes_terminate()
{
	// A size of all ones must not wrap the step to zero and loop forever:
	Bytes bytes = make_wav(1, false, false);
	put_tag(bytes, "junk");
	put32(bytes, 0xffffffffu);
	bytes.resize(64, 0);

	EXPECT_TRUE(DescribeWavProblem(bytes) == L"it has no fmt chunk");
}

int main()
{
	test_too_short();
	test_disguised_files();
	test_missing_chunks();
	test_supported_format_means_damaged_data();
	test_unsupported_formats();
	test_extensible_names_its_real_format();
	test_hostile_chunk_sizes_terminate();
	return 0;
}
