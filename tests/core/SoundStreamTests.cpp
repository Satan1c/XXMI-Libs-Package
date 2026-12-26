// tests/core/SoundStreamTests.cpp
#include "Core/Sound/SoundStream.h"
#include "tests/support/SoundBytes.h"
#include "tests/test_support.h"

#include <filesystem>
#include <fstream>

using namespace xxmi::core;
namespace fs = std::filesystem;

// A directory of its own that goes away with the test.
struct TemporaryDirectory {
	fs::path path = fs::temp_directory_path() / ("xxmi_sound_" + std::to_string(reinterpret_cast<uintptr_t>(this)));

	TemporaryDirectory()
	{
		fs::remove_all(path);
		fs::create_directory(path);
	}

	~TemporaryDirectory()
	{
		fs::remove_all(path);
	}
};

static fs::path asset(const char *name)
{
	return fs::path(XXMI_SOUND_ASSETS) / name;
}

static std::string failure(const fs::path &path)
{
	return failure_of([&] { OpenSoundStream(path.wstring()); });
}

static Bytes make_wav(const Bytes &samples)
{
	Bytes bytes;

	put_tag(bytes, "RIFF");
	put32(bytes, 0);
	put_tag(bytes, "WAVE");

	put_tag(bytes, "fmt ");
	put32(bytes, 16);
	put16(bytes, 1);
	put16(bytes, 1);     // Channels
	put32(bytes, 48000); // Rate
	put32(bytes, 48000);
	put16(bytes, 1);
	put16(bytes, 8);     // Bits

	put_tag(bytes, "data");
	put32(bytes, static_cast<uint32_t>(samples.size()));
	append(bytes, samples);

	return bytes;
}

static void write_file(const fs::path &path, const Bytes &bytes)
{
	std::ofstream file(path, std::ios::binary);
	file.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
}

static void test_extension_chooses_the_reader()
{
	const TemporaryDirectory directory;
	const Bytes samples = {10, 20, 30, 40, 50};

	// The name checks that a path is not squeezed through a narrow string.
	const fs::path wav = directory.path / L"звук.WAV";
	write_file(wav, make_wav(samples));
	EXPECT_TRUE(read_to_end(*OpenSoundStream(wav.wstring()), 2) == samples);

	EXPECT_EQ(known_total(*OpenSoundStream(asset("clicks_tagged.mp3").wstring())), 72000u);

	fs::copy_file(asset("clicks_tagged.mp3"), directory.path / "renamed.wav");
	EXPECT_EQ(failure(directory.path / "renamed.wav"), "it is not a RIFF WAVE file, it looks like an MP3 - rename it to .mp3");
}

static void test_seek_in_a_file()
{
	const auto stream = OpenSoundStream(asset("clicks_tagged.mp3").wstring());
	const Bytes whole = read_to_end(*stream, 1000);

	EXPECT_TRUE(seek_matches(*stream, whole, 40000, 2000));
	EXPECT_TRUE(seek_matches(*stream, whole, 0, 2000));
}

static void test_files_that_do_not_open()
{
	const TemporaryDirectory directory;

	EXPECT_EQ(failure(directory.path / "missing.wav"), "it does not exist");
	EXPECT_EQ(failure(directory.path / "missing.mp3"), "it does not exist");
	EXPECT_EQ(failure(directory.path / "music.wma"), "WMA files cannot be streamed - convert it to MP3 or WAV");
	EXPECT_EQ(failure(directory.path / "music.M4a"), "M4A files cannot be streamed - convert it to MP3 or WAV");
	EXPECT_EQ(failure(directory.path / "music.aac"), "AAC files cannot be streamed - convert it to MP3 or WAV");

	write_file(directory.path / "empty.wav", {});
	write_file(directory.path / "empty.mp3", {});
	EXPECT_EQ(failure(directory.path / "empty.wav"), "it is too short to hold a wav header");
	EXPECT_EQ(failure(directory.path / "empty.mp3"), "it holds no MP3 audio - convert it to MP3 or WAV");

	fs::create_directory(directory.path / "directory.wav");
	fs::create_directory(directory.path / "directory.mp3");
	EXPECT_FALSE(failure(directory.path / "directory.wav").empty());
	EXPECT_FALSE(failure(directory.path / "directory.mp3").empty());
}

static void test_a_file_cut_while_it_plays_is_a_failed_read()
{
	const TemporaryDirectory directory;
	const fs::path wav = directory.path / "cut.wav";

	write_file(wav, make_wav(Bytes(100000, 1)));
	const auto stream = OpenSoundStream(wav.wstring());
	fs::resize_file(wav, 50000);

	EXPECT_TRUE(stream->SeekToFrame(90000));
	EXPECT_EQ(failure_of([&] { read_frames(*stream, 10); }), "it could not be read");
}

int main()
{
	test_extension_chooses_the_reader();
	test_seek_in_a_file();
	test_files_that_do_not_open();
	test_a_file_cut_while_it_plays_is_a_failed_read();

	return 0;
}
