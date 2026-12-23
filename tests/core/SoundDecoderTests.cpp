// tests/core/SoundDecoderTests.cpp
#include "Core/Sound/Sound.h"
#include "tests/test_support.h"

#include <limits>

using namespace xxmi::core;

static void test_extension_chooses_the_decoder()
{
	EXPECT_TRUE(SoundDecoderFor(L"C:\\mods\\click.wav") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"C:\\mods\\music.mp3") == SoundDecoder::MP3);
	EXPECT_TRUE(SoundDecoderFor(L"music.aac") == SoundDecoder::MEDIA_FOUNDATION);
	EXPECT_TRUE(SoundDecoderFor(L"music.m4a") == SoundDecoder::MEDIA_FOUNDATION);
	EXPECT_TRUE(SoundDecoderFor(L"music.wma") == SoundDecoder::MEDIA_FOUNDATION);
}

static void test_extension_case_is_ignored()
{
	EXPECT_TRUE(SoundDecoderFor(L"MUSIC.MP3") == SoundDecoder::MP3);
	EXPECT_TRUE(SoundDecoderFor(L"Music.M4a") == SoundDecoder::MEDIA_FOUNDATION);
}

static void test_only_the_last_extension_of_the_file_name_counts()
{
	EXPECT_TRUE(SoundDecoderFor(L"music.mp3.wav") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"music.wav.mp3") == SoundDecoder::MP3);
	EXPECT_TRUE(SoundDecoderFor(L"pack.mp3\\music") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"pack.mp3/music") == SoundDecoder::WAV);
}

static void test_unknown_extensions_go_to_the_wav_loader()
{
	EXPECT_TRUE(SoundDecoderFor(L"") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"mp3") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"music.") == SoundDecoder::WAV);
	EXPECT_TRUE(SoundDecoderFor(L"music.ogg") == SoundDecoder::WAV);
}

static void test_buffer_limit()
{
	EXPECT_TRUE(fits_sound_buffer(0, 100, 100));
	EXPECT_TRUE(fits_sound_buffer(60, 40, 100));
	EXPECT_TRUE(fits_sound_buffer(100, 0, 100));
	EXPECT_FALSE(fits_sound_buffer(60, 41, 100));
	EXPECT_FALSE(fits_sound_buffer(101, 0, 100));

	// The sum would wrap to a small number:
	EXPECT_FALSE(fits_sound_buffer(60, std::numeric_limits<size_t>::max(), 100));
}

static void test_whole_samples()
{
	EXPECT_TRUE(holds_whole_samples(8, 4));
	EXPECT_FALSE(holds_whole_samples(6, 4));
	EXPECT_FALSE(holds_whole_samples(0, 4));
	EXPECT_FALSE(holds_whole_samples(8, 0));
}

int main()
{
	test_extension_chooses_the_decoder();
	test_extension_case_is_ignored();
	test_only_the_last_extension_of_the_file_name_counts();
	test_unknown_extensions_go_to_the_wav_loader();
	test_buffer_limit();
	test_whole_samples();
	return 0;
}
