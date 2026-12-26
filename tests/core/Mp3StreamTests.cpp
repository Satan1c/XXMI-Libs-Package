// tests/core/Mp3StreamTests.cpp
#include "Core/Sound/Mp3Stream.h"
#include "Core/Sound/StreamedSound.h"
#include "tests/support/FakeVoice.h"
#include "tests/support/SoundBytes.h"
#include "tests/test_support.h"

#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace xxmi::core;

// The signal and the encoder settings are in tests/assets/sound/make_clicks.sh.
static constexpr size_t signal_frames = 72000;
static constexpr size_t click_interval = 12000;
static constexpr size_t first_click = 6000;

static constexpr size_t mp3_frame_samples = 1152;
static constexpr size_t mp3_frame_bytes = 192;

// 576 frames of encoder delay and the 529 of the decoder itself.
static constexpr size_t delay_frames = 1105;

// What the 64 MP3 frames of audio hold after the signal.
static constexpr size_t padding_frames = 64 * mp3_frame_samples - delay_frames - signal_frames;

// dr_mp3 fills a buffer of this size at once.
static constexpr size_t mp3_buffer_bytes = 65536;

// A megabyte, and what the last read brings in beyond it.
static constexpr size_t max_step_bytes = 1024 * 1024 + mp3_buffer_bytes;

// What a seek and a short read after it take once the target is scanned.
static constexpr size_t max_seek_bytes = 4 * mp3_buffer_bytes;

// The ID3v1 and APE tags at the end and the ID3v2 header at the start.
static constexpr size_t mp3_tag_probe_bytes = 3 + 32 + 10;

static const std::string no_mp3_audio = "it holds no MP3 audio";
static const std::string format_change =
	"its MP3 format changes part way, which cannot be streamed - convert it to one sample rate and channel count";

static Bytes read_asset(const std::string &name)
{
	std::ifstream asset(std::string(XXMI_SOUND_ASSETS) + "/" + name, std::ios::binary);
	Bytes bytes{std::istreambuf_iterator<char>(asset), std::istreambuf_iterator<char>()};

	EXPECT_FALSE(bytes.empty());
	return bytes;
}

static Bytes tagged_mp3()
{
	return read_asset("clicks_tagged.mp3");
}

static Bytes headerless_mp3()
{
	return read_asset("clicks_headerless.mp3");
}

static std::unique_ptr<SoundStream> open_mp3(const Bytes &mp3, ReadLog *log = nullptr)
{
	return open_bytes(OpenMp3Stream, mp3, log);
}

static std::string mp3_failure(const Bytes &mp3)
{
	return open_failure(OpenMp3Stream, mp3);
}

static Bytes decode(const Bytes &mp3)
{
	return read_to_end(*open_mp3(mp3), 1000);
}

static int16_t sample_at(const Bytes &pcm, const size_t frame)
{
	int16_t sample;
	std::memcpy(&sample, &pcm[frame * sizeof(sample)], sizeof(sample));
	return sample;
}

static size_t frame_count(const Bytes &pcm)
{
	return pcm.size() / sizeof(int16_t);
}

static size_t loudest_frame(const Bytes &pcm, const size_t begin, const size_t end)
{
	size_t loudest = begin;

	for (size_t frame = begin; frame < end; frame++) {
		if (std::abs(sample_at(pcm, frame)) > std::abs(sample_at(pcm, loudest)))
			loudest = frame;
	}

	return loudest;
}

// Every click peaks where the signal has it, `shift` frames later.
static void check_clicks(const Bytes &pcm, const size_t shift)
{
	for (size_t begin = shift; begin + click_interval <= shift + signal_frames; begin += click_interval)
		EXPECT_EQ(loudest_frame(pcm, begin, begin + click_interval), begin + first_click);
}

static bool starts_alike(const Bytes &pcm, const Bytes &whole, const size_t frames)
{
	const size_t bytes = frames * sizeof(int16_t);
	return pcm.size() >= bytes && whole.size() >= bytes && std::equal(pcm.begin(), pcm.begin() + bytes, whole.begin());
}

static bool ends_alike(const Bytes &pcm, const Bytes &whole, const size_t frames)
{
	const size_t bytes = frames * sizeof(int16_t);
	return pcm.size() >= bytes && whole.size() >= bytes && std::equal(pcm.end() - bytes, pcm.end(), whole.end() - bytes);
}

static bool is_silent(const Bytes &pcm, const size_t begin)
{
	return std::all_of(pcm.begin() + begin * sizeof(int16_t), pcm.end(), [](const uint8_t byte) { return !byte; });
}

static void overwrite(Bytes &bytes, const size_t offset, const Bytes &replacement)
{
	std::copy(replacement.begin(), replacement.end(), bytes.begin() + offset);
}

static size_t find_text(const Bytes &bytes, const std::string &text)
{
	const auto found = std::search(bytes.begin(), bytes.end(), text.begin(), text.end());

	EXPECT_TRUE(found != bytes.end());
	return static_cast<size_t>(found - bytes.begin());
}

static Bytes with_encoder_name(const Bytes &name)
{
	Bytes mp3 = tagged_mp3();
	overwrite(mp3, find_text(mp3, "LAME"), name);
	return mp3;
}

static Bytes with_encoder_tag(const Bytes &name, const uint16_t delay, const uint16_t padding)
{
	constexpr size_t delay_offset = 21;

	// Two 12-bit fields.
	const Bytes delay_and_padding = {
		static_cast<uint8_t>(delay >> 4),
		static_cast<uint8_t>(delay << 4 | padding >> 8),
		static_cast<uint8_t>(padding),
	};

	Bytes mp3 = with_encoder_name(name);
	overwrite(mp3, find_text(tagged_mp3(), "LAME") + delay_offset, delay_and_padding);

	return mp3;
}

static Bytes with_tag_frame_count(const Bytes &count)
{
	Bytes mp3 = tagged_mp3();
	overwrite(mp3, find_text(mp3, "Info") + 8, count);
	return mp3;
}

static Bytes with_tag_byte_count(const size_t count, Bytes mp3 = tagged_mp3())
{
	const Bytes big_endian = {
		static_cast<uint8_t>(count >> 24),
		static_cast<uint8_t>(count >> 16),
		static_cast<uint8_t>(count >> 8),
		static_cast<uint8_t>(count),
	};

	overwrite(mp3, find_text(mp3, "Info") + 12, big_endian);
	return mp3;
}

// Long enough that dr_mp3's buffer holds only a small part of it.
static Bytes long_mp3(Bytes mp3)
{
	const Bytes audio = headerless_mp3();

	for (size_t i = 0; i < 40; i++)
		append(mp3, audio);

	return mp3;
}

// Several steps of a scan long.
static Bytes several_megabytes_of_mp3()
{
	const Bytes part = long_mp3(headerless_mp3());
	Bytes mp3;

	while (mp3.size() < 4 * max_step_bytes)
		append(mp3, part);

	return mp3;
}

static void test_format()
{
	const auto stream = open_mp3(tagged_mp3());

	EXPECT_EQ(stream->Format().sample_rate, 48000u);
	EXPECT_EQ(stream->Format().channels, 1);
	EXPECT_EQ(stream->Format().bits_per_sample, 16);
	EXPECT_FALSE(stream->Format().is_float);
	EXPECT_EQ(stream->Format().BytesPerFrame(), 2u);
}

static void test_tagged_file_starts_and_ends_with_the_signal()
{
	const auto stream = open_mp3(tagged_mp3());
	EXPECT_EQ(known_total(*stream), signal_frames);

	const Bytes pcm = read_to_end(*stream, 1000);
	EXPECT_EQ(frame_count(pcm), signal_frames);
	check_clicks(pcm, 0);

	EXPECT_TRUE(read_frames(*stream, 1000).empty());
	EXPECT_EQ(stream->CountTotalFrames(), signal_frames);
}

static void test_read_size_does_not_change_the_samples()
{
	const Bytes whole = decode(tagged_mp3());

	for (const size_t frames : {1, 383, 384, 385, 1152, 5000, 100000})
		EXPECT_TRUE(read_to_end(*open_mp3(tagged_mp3()), frames) == whole);
}

static void check_seeks(const Bytes &mp3)
{
	const Bytes whole = decode(mp3);
	const size_t total = frame_count(whole);
	const auto stream = open_mp3(mp3);

	// The step shares no factor with the 1152 frames of an MP3 frame, and the order goes back and forth.
	for (size_t i = 0; i < 100; i++)
		EXPECT_TRUE(seek_matches(*stream, whole, i * 104729 % total, 2000));

	for (const size_t frame : {total - 1, size_t{0}, size_t{1}, total - 1000})
		EXPECT_TRUE(seek_matches(*stream, whole, frame, 2000));
}

static void test_seeks_match_a_read_from_the_start()
{
	check_seeks(tagged_mp3());
	check_seeks(headerless_mp3());
	check_seeks(long_mp3(headerless_mp3()));
}

static void test_seek_past_the_end_stops_at_the_end()
{
	const Bytes whole = decode(tagged_mp3());
	const auto stream = open_mp3(tagged_mp3());

	EXPECT_TRUE(stream->SeekToFrame(signal_frames));
	EXPECT_TRUE(read_frames(*stream, 1).empty());

	EXPECT_FALSE(stream->SeekToFrame(signal_frames + 1));
	EXPECT_TRUE(read_frames(*stream, 1).empty());
	EXPECT_FALSE(stream->SeekToFrame(std::numeric_limits<uint64_t>::max()));
	EXPECT_TRUE(read_frames(*stream, 1).empty());

	EXPECT_TRUE(seek_matches(*stream, whole, 100, 2000));
}

static void test_a_far_seek_is_scanned_for_in_short_steps()
{
	const Bytes mp3 = several_megabytes_of_mp3();
	const Bytes whole = decode(mp3);
	const uint64_t target = frame_count(whole) - 5000;
	ReadLog log;
	const auto stream = open_mp3(mp3, &log);
	size_t steps = 0;

	for (bool ready = false; !ready; steps++) {
		const size_t bytes_before = log.bytes_read;
		ready = stream->PrepareSeek(target);
		EXPECT_TRUE(log.bytes_read - bytes_before <= max_step_bytes);
	}

	EXPECT_TRUE(steps >= 4);

	const size_t bytes_scanned = log.bytes_read;
	EXPECT_TRUE(seek_matches(*stream, whole, target, 2000));
	EXPECT_TRUE(log.bytes_read - bytes_scanned <= max_seek_bytes);

	// Everything before the target is scanned too.
	EXPECT_TRUE(stream->PrepareSeek(target / 2));
	EXPECT_TRUE(stream->PrepareSeek(0));
}

static void test_a_seek_behind_the_played_part_scans_nothing()
{
	const Bytes mp3 = several_megabytes_of_mp3();
	const Bytes whole = decode(mp3);
	constexpr size_t played_frames = 40 * 48000;
	ReadLog log;

	const auto playing = open_mp3(mp3, &log);
	read_frames(*playing, played_frames);
	EXPECT_TRUE(log.bytes_read < max_step_bytes);

	const auto next = open_mp3(mp3, &log);
	next->ShareSeekTable(playing->SeekTable());

	const size_t bytes_before = log.bytes_read;
	EXPECT_TRUE(next->PrepareSeek(played_frames - 2 * 48000));
	EXPECT_EQ(log.bytes_read, bytes_before);

	EXPECT_TRUE(seek_matches(*next, whole, played_frames - 2 * 48000, 2000));
	EXPECT_TRUE(log.bytes_read - bytes_before <= max_seek_bytes);
}

static void test_the_table_of_another_file_is_not_used()
{
	const Bytes tagged = tagged_mp3();
	const auto other = open_mp3(long_mp3(headerless_mp3()));
	EXPECT_TRUE(other->SeekToFrame(200000));

	const auto stream = open_mp3(tagged);
	stream->ShareSeekTable(other->SeekTable());
	stream->ShareSeekTable(nullptr);

	EXPECT_TRUE(seek_matches(*stream, decode(tagged), 60000, 2000));
}

// Padding of several MP3 frames has a point of the seek table in it.
static void test_a_seek_into_the_padding_is_past_the_end()
{
	const Bytes audio = headerless_mp3();
	Bytes mp3 = with_tag_byte_count(0, with_encoder_tag({'L', 'A', 'M', 'E'}, 576, 4095));
	append(mp3, Bytes(audio.begin(), audio.begin() + 22 * mp3_frame_bytes));

	const Bytes whole = decode(mp3);
	const size_t total = frame_count(whole);
	const size_t second_point = 84 * mp3_frame_samples - delay_frames;
	EXPECT_TRUE(total < second_point && second_point < total + 3000);

	const auto stream = open_mp3(mp3);

	for (const size_t frame : {second_point - 1, second_point, second_point + 1, total + 1}) {
		EXPECT_FALSE(stream->SeekToFrame(frame));
		EXPECT_TRUE(read_frames(*stream, 1).empty());
	}

	EXPECT_TRUE(stream->SeekToFrame(total));
	EXPECT_TRUE(seek_matches(*stream, whole, total - 100, 2000));
}

// The second play starts in one step, where the first had to scan.
static void test_plays_of_a_sound_share_the_scan()
{
	const Bytes mp3 = several_megabytes_of_mp3();
	const double start_ms = frame_count(decode(mp3)) / 48.0 - 1000.0;
	const auto opened = open_mp3(mp3);
	StreamedSound sound(L"SoundTest", L"song.mp3", false, *opened);

	const StreamHost host = {
		.open = [&mp3](const std::wstring &) { return open_mp3(mp3); },
		.report_failure = [](const std::wstring &, const std::wstring &, const char *) { EXPECT_TRUE(false); },
		.report_start_outside = [](const std::wstring &, double) { EXPECT_TRUE(false); },
		.report_silence_cut = [](const std::wstring &, double) {},
	};

	const auto steps_to_start = [&] {
		const auto session = sound.Play(start_ms, make_fake_voice(std::make_shared<VoiceControl>()));
		size_t steps = 0;

		for (; session->Status() == SoundStatus::LOADING; steps++)
			EXPECT_TRUE(session->Advance(host));

		EXPECT_EQ(sound.PositionMs(), start_ms);
		return steps;
	};

	EXPECT_TRUE(steps_to_start() >= 4);
	EXPECT_EQ(steps_to_start(), size_t{1});
}

static void test_seek_to_the_start_reads_nothing()
{
	const Bytes mp3 = long_mp3(headerless_mp3());
	const Bytes start = read_frames(*open_mp3(mp3), 1000);
	ReadLog log;
	const auto stream = open_mp3(mp3, &log);

	read_frames(*stream, 100000);
	const size_t bytes_before = log.bytes_read;

	EXPECT_TRUE(stream->SeekToFrame(0));
	EXPECT_EQ(log.bytes_read, bytes_before);
	EXPECT_TRUE(read_frames(*stream, 1000) == start);
}

static void test_headerless_file_has_no_total_until_counted()
{
	const auto stream = open_mp3(headerless_mp3());
	EXPECT_FALSE(stream->TotalFrames().has_value());

	const Bytes start = read_frames(*stream, 30000);
	const size_t total = headerless_mp3().size() / mp3_frame_bytes * mp3_frame_samples;
	EXPECT_EQ(stream->CountTotalFrames(), total);
	EXPECT_EQ(known_total(*stream), total);

	Bytes whole = start;
	append(whole, read_to_end(*stream, 1000));
	EXPECT_EQ(frame_count(whole), total);
	EXPECT_TRUE(whole == decode(headerless_mp3()));

	// Without a tag there is no telling how long the delay is.
	check_clicks(whole, delay_frames);
}

static void test_an_empty_encoder_name_keeps_the_delay()
{
	const Bytes empty = decode(with_encoder_name(Bytes(9, 0)));
	EXPECT_EQ(frame_count(empty), (tagged_mp3().size() / mp3_frame_bytes - 1) * mp3_frame_samples);
	check_clicks(empty, delay_frames);

	const Bytes unknown = decode(with_encoder_name({'G', 'O', 'G', 'O', '3', '.', '1', '3', ' '}));
	EXPECT_EQ(frame_count(unknown), signal_frames);
	check_clicks(unknown, 0);
}

static void check_trim(const Bytes &mp3, const size_t start, const size_t end)
{
	const Bytes untrimmed = decode(with_encoder_name(Bytes(9, 0)));
	const Bytes expected(untrimmed.begin() + start * sizeof(int16_t), untrimmed.end() - end * sizeof(int16_t));
	const auto stream = open_mp3(mp3);

	EXPECT_EQ(known_total(*stream), frame_count(expected));
	EXPECT_TRUE(read_to_end(*stream, 1000) == expected);
	EXPECT_EQ(stream->CountTotalFrames(), frame_count(expected));
	EXPECT_TRUE(seek_matches(*stream, expected, 50000, 2000));
}

static void test_trim_follows_the_tag_as_in_bass()
{
	const Bytes lame = {'L', 'A', 'M', 'E'};
	const Bytes unknown = {'A', 'B', 'C', 'D'};
	const Bytes first_byte_zero = {0, 'A', 'M', 'E'};

	for (const Bytes &name : {lame, unknown}) {
		check_trim(with_encoder_tag(name, 0, 0), 0, 0);
		check_trim(with_encoder_tag(name, 0, 1), 529, 0);
		check_trim(with_encoder_tag(name, 0, 1000), 529, 471);
		check_trim(with_encoder_tag(name, 1, 0), 530, 0);
		check_trim(with_encoder_tag(name, 576, 0), 1105, 0);
		check_trim(with_encoder_tag(name, 576, 528), 1105, 0);
		check_trim(with_encoder_tag(name, 576, 530), 1105, 1);
	}

	check_trim(with_encoder_tag(first_byte_zero, 576, 1000), 0, 0);
}

// The tag frame shortened to 56 kbps, which is 168 bytes.
// That leaves 27 bytes from the encoder name to its end, of which the delay and padding need 24.
static Bytes short_tag_frame_mp3()
{
	constexpr size_t short_frame_bytes = 168;
	Bytes mp3 = tagged_mp3();

	EXPECT_EQ(mp3[2] >> 4, 5); // 64 kbps
	mp3[2] = static_cast<uint8_t>((mp3[2] & 0x0f) | 4 << 4);

	EXPECT_EQ(short_frame_bytes - find_text(mp3, "LAME"), 27u);
	mp3.erase(mp3.begin() + short_frame_bytes, mp3.begin() + mp3_frame_bytes);

	return mp3;
}

static void test_short_tag_frame_is_not_played()
{
	const auto stream = open_mp3(short_tag_frame_mp3());
	EXPECT_EQ(known_total(*stream), signal_frames);
	EXPECT_TRUE(read_to_end(*stream, 1000) == decode(tagged_mp3()));
}

// The tag starts in a frame of this size and goes on in the next one, whose header hides 4 of its bytes.
static Bytes split_tag_mp3(const uint8_t bitrate_index, const size_t tag_frame_bytes)
{
	Bytes mp3 = with_tag_byte_count(0);
	const Bytes header(mp3.begin(), mp3.begin() + 4);

	mp3[2] = static_cast<uint8_t>((mp3[2] & 0x0f) | bitrate_index << 4);
	overwrite(mp3, tag_frame_bytes, header);
	mp3.insert(mp3.begin() + mp3_frame_bytes, tag_frame_bytes, 0);

	return mp3;
}

static void check_split_tag(const Bytes &mp3)
{
	const Bytes whole = decode(tagged_mp3());
	const auto stream = open_mp3(mp3);
	const Bytes pcm = read_to_end(*stream, 1000);

	// The second MP3 frame holds no audio of its own, so it plays as silence.
	EXPECT_EQ(frame_count(pcm), signal_frames + mp3_frame_samples);
	EXPECT_TRUE(ends_alike(pcm, whole, signal_frames));
	EXPECT_EQ(stream->CountTotalFrames(), frame_count(pcm));
}

static void test_a_tag_may_go_on_past_its_frame()
{
	check_split_tag(split_tag_mp3(1, 96));  // ends in the seek table
	check_split_tag(split_tag_mp3(3, 144)); // ends in the encoder tag
}

static void test_junk_before_the_tag_changes_nothing()
{
	const Bytes whole = decode(tagged_mp3());

	for (const size_t size : {1, 300, 5000}) {
		Bytes mp3(size, 0x55);
		append(mp3, tagged_mp3());

		EXPECT_EQ(known_total(*open_mp3(mp3)), signal_frames);
		EXPECT_TRUE(decode(mp3) == whole);
		check_seeks(mp3);
	}
}

// LAME writes the tag at the same offset with and without a CRC.
static void test_a_crc_does_not_move_the_tag()
{
	const Bytes whole = decode(tagged_mp3());
	const size_t tag = find_text(tagged_mp3(), "Info");

	Bytes mp3 = tagged_mp3();
	mp3[1] &= 0xfe; // the protection bit
	overwrite(mp3, 4, Bytes(tag - 4, 0xff));

	EXPECT_EQ(known_total(*open_mp3(mp3)), signal_frames);
	EXPECT_TRUE(decode(mp3) == whole);

	// Behind the CRC and a whole side info it is no tag, so its frame plays.
	mp3.insert(mp3.begin() + tag, 2, 0);
	mp3.erase(mp3.begin() + mp3_frame_bytes, mp3.begin() + mp3_frame_bytes + 2);

	EXPECT_FALSE(open_mp3(mp3)->TotalFrames().has_value());
	EXPECT_EQ(frame_count(decode(mp3)), tagged_mp3().size() / mp3_frame_bytes * mp3_frame_samples);
}

static constexpr uint32_t ape_version = 2000;
static constexpr uint32_t ape_has_header = 0x80000000;
static constexpr size_t ape_header_bytes = 32;

// The footer's size field counts the footer too.
static Bytes ape_tag(const Bytes &body, const uint32_t version = ape_version, const uint32_t flags = 0)
{
	constexpr uint32_t footer_bytes = 32;
	Bytes tag = body;

	put_tag(tag, "APET");
	put_tag(tag, "AGEX");
	put32(tag, version);
	put32(tag, static_cast<uint32_t>(body.size()) + footer_bytes);
	put32(tag, 1);
	put32(tag, flags);
	tag.resize(body.size() + footer_bytes, 0);

	return tag;
}

static void test_an_ape_tag_is_not_played()
{
	const Bytes mp3 = headerless_mp3();

	// The body holds MP3 frames, which would play.
	for (const size_t mp3_frames : {1, 3}) {
		Bytes with_tag = mp3;
		append(with_tag, ape_tag(Bytes(mp3.begin(), mp3.begin() + mp3_frames * mp3_frame_bytes)));

		EXPECT_TRUE(decode(with_tag) == decode(mp3));
	}
}

// The tag's byte count may be 1% off, so the audio is `bytes` long if both limits for that length are accepted.
static void check_audio_size(const Bytes &tail, const size_t bytes)
{
	for (const size_t count : {bytes - bytes / 100, bytes + bytes / 100}) {
		Bytes mp3 = with_tag_byte_count(count);
		append(mp3, tail);

		EXPECT_TRUE(open_mp3(mp3)->TotalFrames().has_value());
	}
}

static void test_an_ape_tag_is_cut_as_in_bass()
{
	const size_t audio = tagged_mp3().size();
	const Bytes body(1000, 0x55);
	const Bytes header(ape_header_bytes, 0x55);

	Bytes unannounced = header;
	append(unannounced, ape_tag(body));

	Bytes announced = header;
	append(announced, ape_tag(body, ape_version, ape_has_header));

	check_audio_size(ape_tag(body), audio);
	check_audio_size(announced, audio);
	check_audio_size(unannounced, audio + ape_header_bytes);
	check_audio_size(ape_tag(body, ape_version, ape_has_header), audio - ape_header_bytes);

	for (const Bytes &refused : {ape_tag(body, 1000), ape_tag(body, ape_version, 1 << 3)})
		check_audio_size(refused, audio + refused.size());
}

static void check_byte_count(const size_t count, const bool is_right)
{
	const Bytes id3v1_name = {'T', 'A', 'G'};
	Bytes in_tags(50, 0x55);

	append(in_tags, with_tag_byte_count(count));
	append(in_tags, ape_tag(Bytes(1000, 0x55)));
	append(in_tags, id3v1_name);
	in_tags.resize(in_tags.size() + 125, 0);

	const Bytes untrimmed = decode(with_encoder_name(Bytes(9, 0)));

	for (const Bytes &mp3 : {with_tag_byte_count(count), in_tags}) {
		const auto stream = open_mp3(mp3);

		EXPECT_EQ(stream->TotalFrames().has_value(), is_right);
		EXPECT_TRUE(read_to_end(*stream, 1000) == (is_right ? decode(tagged_mp3()) : untrimmed));
		EXPECT_EQ(stream->CountTotalFrames(), is_right ? signal_frames : frame_count(untrimmed));
	}
}

static void test_a_tag_with_a_wrong_byte_count_trims_nothing()
{
	const size_t size = tagged_mp3().size();
	const size_t tolerance = size / 100;

	for (const size_t count : {size_t{0}, size - tolerance, size, size + tolerance})
		check_byte_count(count, true);

	for (const size_t count : {size_t{1}, size - tolerance - 1, size + tolerance + 1, size_t{0xffffffff}})
		check_byte_count(count, false);
}

static void check_wrong_byte_counts(const std::string &encoder, const std::vector<size_t> &counts, const bool trims)
{
	const Bytes named = with_encoder_name(Bytes(encoder.begin(), encoder.end()));
	const Bytes expected = decode(trims ? tagged_mp3() : with_encoder_name(Bytes(9, 0)));

	for (const size_t count : counts) {
		const auto stream = open_mp3(with_tag_byte_count(count, named));

		EXPECT_FALSE(stream->TotalFrames().has_value());
		EXPECT_TRUE(read_to_end(*stream, 1000) == expected);
		EXPECT_EQ(stream->CountTotalFrames(), frame_count(expected));
	}
}

// BASS compares the two sizes as signed 32-bit numbers, so far too large counts as too small.
static void test_old_lame_versions_may_have_a_larger_byte_count()
{
	const size_t size = tagged_mp3().size();
	const size_t tolerance = size / 100;
	const std::vector<size_t> too_large = {size + tolerance + 1, size * 2, size + 0x7fffffff};
	const std::vector<size_t> too_small = {1, size - tolerance - 1, size + 0x80000000, 0xffffffff};

	for (const std::string encoder : {"LAME3.90.", "LAME3.92 ", "LAME3.97b", "LAME3.9", "LAME3.", "LAME3x 97"}) {
		check_wrong_byte_counts(encoder, too_large, true);
		check_wrong_byte_counts(encoder, too_small, false);
	}

	for (const std::string encoder : {"LAME3.98 ", "LAME3.98r", "LAME3.100", "LAME3. 98", "LAME4.0 ", "LAME2.97 ", "GOGO3.13 "}) {
		check_wrong_byte_counts(encoder, too_large, false);
		check_wrong_byte_counts(encoder, too_small, false);
	}
}

static void test_truncated_file_ends_where_its_audio_does()
{
	// Without its byte count, the tag still counts for the shorter file.
	const Bytes mp3 = with_tag_byte_count(0);
	const Bytes whole = decode(mp3);

	// The cut is inside an MP3 frame, which still takes up its time.
	constexpr size_t whole_mp3_frames = 20;
	const Bytes cut(mp3.begin(), mp3.begin() + (whole_mp3_frames + 1) * mp3_frame_bytes + 50);
	constexpr size_t intact_frames = whole_mp3_frames * mp3_frame_samples - delay_frames;
	constexpr size_t real_frames = intact_frames + mp3_frame_samples - padding_frames;

	const auto stream = open_mp3(cut);
	EXPECT_EQ(known_total(*stream), signal_frames);

	const Bytes pcm = read_to_end(*stream, 1000);
	EXPECT_EQ(frame_count(pcm), real_frames);
	EXPECT_TRUE(starts_alike(pcm, whole, intact_frames));
	EXPECT_TRUE(read_frames(*stream, 1).empty());

	EXPECT_FALSE(stream->SeekToFrame(signal_frames - 1));
	EXPECT_TRUE(read_frames(*stream, 1).empty());
	EXPECT_TRUE(seek_matches(*stream, pcm, 10000, 2000));

	EXPECT_EQ(stream->CountTotalFrames(), real_frames);
	EXPECT_EQ(known_total(*stream), real_frames);
}

static void test_a_cut_last_mp3_frame_takes_up_its_time()
{
	const Bytes mp3 = headerless_mp3();
	const Bytes whole = decode(mp3);
	const size_t last_offset = mp3.size() - mp3_frame_bytes;
	const size_t frames_before = frame_count(whole) - mp3_frame_samples;

	// A header is 4 bytes, and the side info after it 17.
	for (const size_t kept : {1, 3, 4, 10, 20, 100}) {
		const Bytes cut(mp3.begin(), mp3.begin() + last_offset + kept);
		const Bytes pcm = decode(cut);

		EXPECT_EQ(frame_count(pcm), frames_before + (kept < 4 ? 0 : mp3_frame_samples));
		EXPECT_TRUE(starts_alike(pcm, whole, frames_before));

		if (kept < 21)
			EXPECT_TRUE(is_silent(pcm, frames_before));

		check_seeks(cut);
	}
}

static void test_every_truncation_ends_cleanly()
{
	const Bytes mp3 = with_tag_byte_count(0);
	const Bytes whole = decode(mp3);

	for (size_t size = 0; size < 6 * mp3_frame_bytes; size += 7) {
		const Bytes cut(mp3.begin(), mp3.begin() + size);
		const std::string failure = mp3_failure(cut);

		if (failure.empty()) {
			const Bytes pcm = decode(cut);
			const size_t intact_samples = (size / mp3_frame_bytes - 1) * mp3_frame_samples;

			EXPECT_FALSE(pcm.empty());
			EXPECT_TRUE(starts_alike(pcm, whole, std::min(frame_count(pcm), intact_samples - std::min(intact_samples, delay_frames))));
		} else {
			EXPECT_TRUE(failure == no_mp3_audio || failure == "it holds no complete audio");
		}
	}

	EXPECT_EQ(mp3_failure(Bytes(mp3.begin(), mp3.begin() + mp3_frame_bytes)), "it holds no complete audio");
}

static void test_tag_frame_count_is_not_trusted()
{
	const Bytes whole = decode(tagged_mp3());

	for (const Bytes &count : {Bytes{0xff, 0xff, 0xff, 0xfe}, Bytes{0, 0, 0, 10}, Bytes{0, 0, 0, 0}}) {
		const Bytes mp3 = with_tag_frame_count(count);
		const auto stream = open_mp3(mp3);

		EXPECT_EQ(stream->TotalFrames().has_value(), count.back() != 0);
		EXPECT_TRUE(read_to_end(*stream, 1000) == whole);
		EXPECT_EQ(stream->CountTotalFrames(), signal_frames);
		check_seeks(mp3);
	}
}

static void test_a_tag_without_a_frame_count_still_trims_the_end()
{
	Bytes mp3 = tagged_mp3();
	const size_t tag = find_text(mp3, "Info");

	// The fields after it move up, and the room it leaves goes to the end of the frame.
	mp3[tag + 7] &= 0xfe;
	mp3.erase(mp3.begin() + tag + 8, mp3.begin() + tag + 12);
	mp3.insert(mp3.begin() + mp3_frame_bytes - 4, 4, 0);

	const auto stream = open_mp3(mp3);
	EXPECT_FALSE(stream->TotalFrames().has_value());
	EXPECT_TRUE(read_to_end(*stream, 1000) == decode(tagged_mp3()));
	EXPECT_EQ(stream->CountTotalFrames(), signal_frames);
}

// The most a tag can hold: 4095 of padding, less the 529 of the decoder, spans several MP3 frames.
static void test_long_padding_is_trimmed_from_the_real_end()
{
	constexpr size_t lost_mp3_frames = 30;
	constexpr size_t trimmed_frames = 4095 - 529;

	const Bytes whole = decode(headerless_mp3());
	const Bytes mp3 = with_tag_byte_count(0, with_encoder_tag({'L', 'A', 'M', 'E'}, 576, 4095));

	const Bytes cut(mp3.begin(), mp3.end() - lost_mp3_frames * mp3_frame_bytes);
	const Bytes expected(whole.begin() + delay_frames * sizeof(int16_t),
		whole.end() - (lost_mp3_frames * mp3_frame_samples + trimmed_frames) * sizeof(int16_t));

	const auto stream = open_mp3(cut);
	EXPECT_TRUE(read_to_end(*stream, 1000) == expected);
	EXPECT_EQ(stream->CountTotalFrames(), frame_count(expected));
	check_seeks(cut);
}

static void test_the_count_is_what_reading_returns_before_long_junk()
{
	constexpr size_t lookahead_bytes = 1024 * 1024;
	const Bytes mp3 = with_tag_byte_count(0, with_encoder_tag({'L', 'A', 'M', 'E'}, 576, 4095));

	// The end comes into reach only after part of the padding has played, or never.
	for (const size_t junk : {lookahead_bytes - 300, lookahead_bytes + 1}) {
		Bytes with_junk = mp3;
		with_junk.resize(mp3.size() + junk, 0);

		const auto stream = open_mp3(with_junk);
		const uint64_t counted = stream->CountTotalFrames();
		const size_t played = frame_count(read_to_end(*stream, 1000));

		EXPECT_EQ(counted, played);
		EXPECT_EQ(played == signal_frames + padding_frames, junk > lookahead_bytes);
		EXPECT_TRUE(played > frame_count(decode(mp3)));
	}
}

// The same bytes on every run and with every compiler.
static Bytes make_noise(const size_t size, uint32_t state)
{
	Bytes noise(size);

	for (uint8_t &byte : noise) {
		state = state * 1664525 + 1013904223;
		byte = static_cast<uint8_t>(state >> 24);
	}

	return noise;
}

static void test_files_without_audio_are_refused()
{
	EXPECT_EQ(mp3_failure({}), no_mp3_audio);
	EXPECT_EQ(mp3_failure(Bytes(5, 0xff)), no_mp3_audio);
	EXPECT_EQ(mp3_failure(Bytes(100000, 0)), no_mp3_audio + " - convert it to MP3 or WAV");
	EXPECT_EQ(mp3_failure({'O', 'g', 'g', 'S', 0, 0, 0, 0}), "it holds no MP3 audio, it looks like an Ogg - convert it to MP3 or WAV");

	// An ID3v2 tag that claims 256 MB.
	EXPECT_EQ(mp3_failure({'I', 'D', '3', 4, 0, 0, 0x7f, 0x7f, 0x7f, 0x7f, 0, 0, 0, 0}), no_mp3_audio);

	ReadLog log;
	EXPECT_EQ(failure_of([&] { open_mp3(Bytes(8 * 1024 * 1024, 0), &log); }), "it holds no MP3 audio in its first megabyte - convert it to MP3 or WAV");
	EXPECT_TRUE(log.bytes_read < 1024 * 1024 + 2 * mp3_buffer_bytes);
}

// A failure is fine, and so is less audio.
// The sanitizers and the end of the test are what is checked.
static void play_damaged(const Bytes &mp3)
{
	const std::string failure = failure_of([&] {
		const auto stream = open_mp3(mp3);

		read_to_end(*stream, 1000);
		const bool reached = stream->SeekToFrame(30000);
		EXPECT_TRUE(reached || read_frames(*stream, 1).empty());
		EXPECT_TRUE(stream->CountTotalFrames() < 10 * signal_frames);
	});

	EXPECT_TRUE(failure.empty() || failure.rfind("it", 0) == 0);
}

static void test_damaged_files_do_no_harm()
{
	for (uint32_t seed = 0; seed < 50; seed++) {
		const Bytes noise = make_noise(4000, seed);
		play_damaged(noise);

		Bytes replaced = tagged_mp3();
		overwrite(replaced, seed * 160, Bytes(noise.begin(), noise.begin() + 1000));
		play_damaged(replaced);

		Bytes scattered = tagged_mp3();
		for (size_t i = 0; i + 1 < noise.size(); i += 40)
			scattered[(noise[i] << 8 | noise[i + 1]) % scattered.size()] = noise[i + 2];
		play_damaged(scattered);
	}
}

static void test_damage_in_the_middle_does_not_end_the_sound()
{
	Bytes mp3 = tagged_mp3();
	overwrite(mp3, 20 * mp3_frame_bytes + 30, Bytes(500, 0));

	EXPECT_TRUE(frame_count(decode(mp3)) > signal_frames - 8 * mp3_frame_samples);
}

static void test_damage_costs_the_mp3_frames_whose_header_it_hits()
{
	const Bytes whole = decode(headerless_mp3());
	Bytes mp3 = headerless_mp3();

	// From inside frame 20 to inside frame 22.
	overwrite(mp3, 20 * mp3_frame_bytes + 100, Bytes(2 * mp3_frame_bytes, 0));

	const Bytes pcm = decode(mp3);
	EXPECT_EQ(frame_count(pcm), frame_count(whole) - 2 * mp3_frame_samples);
	EXPECT_TRUE(starts_alike(pcm, whole, 20 * mp3_frame_samples));

	check_seeks(mp3);
	check_seeks(long_mp3(mp3));
}

static void test_mp3_frames_without_their_data_take_up_their_time()
{
	const Bytes mp3 = headerless_mp3();
	const Bytes whole = decode(mp3);

	// Only some MP3 frames have data in the ones before them, so every cut is tried.
	for (size_t first = 1; first < 40; first++) {
		const Bytes cut(mp3.begin() + first * mp3_frame_bytes, mp3.end());
		const Bytes pcm = decode(cut);
		const size_t total = frame_count(whole) - first * mp3_frame_samples;

		EXPECT_EQ(frame_count(pcm), total);
		EXPECT_TRUE(ends_alike(pcm, whole, total - 6 * mp3_frame_samples));
	}

	check_seeks(Bytes(mp3.begin() + 7 * mp3_frame_bytes, mp3.end()));
}

static void test_a_bad_side_info_takes_up_its_time()
{
	const Bytes whole = decode(headerless_mp3());
	Bytes mp3 = headerless_mp3();

	overwrite(mp3, 20 * mp3_frame_bytes + 4, Bytes(17, 0xff));

	const Bytes pcm = decode(mp3);
	EXPECT_EQ(frame_count(pcm), frame_count(whole));
	EXPECT_TRUE(starts_alike(pcm, whole, 20 * mp3_frame_samples));

	check_seeks(mp3);
}

static void test_format_change_is_reported()
{
	Bytes mp3 = headerless_mp3();

	// Silent stereo frames: the channel mode is in the last byte of the frame header.
	for (size_t offset = 30 * mp3_frame_bytes; offset < mp3.size(); offset += mp3_frame_bytes) {
		mp3[offset + 3] &= 0x3f;
		overwrite(mp3, offset + 4, Bytes(mp3_frame_bytes - 4, 0));
	}

	EXPECT_EQ(failure_of([&] { decode(mp3); }), format_change);

	const auto stream = open_mp3(mp3);
	EXPECT_TRUE(stream->SeekToFrame(20 * mp3_frame_samples));
	EXPECT_EQ(failure_of([&] { (void)stream->SeekToFrame(40 * mp3_frame_samples); }), format_change);
	EXPECT_EQ(failure_of([&] { read_frames(*stream, 1); }), format_change);
}

static void test_opening_reads_only_the_front()
{
	Bytes art = {'I', 'D', '3', 4, 0, 0, 0, 0x10, 0, 0}; // 256 KB of tag
	art.resize(10 + 0x10 * 128 * 128, 0xff);

	for (const Bytes &front : {Bytes(), tagged_mp3(), art}) {
		ReadLog log;
		open_mp3(long_mp3(front), &log);

		EXPECT_TRUE(log.bytes_read <= mp3_buffer_bytes + mp3_tag_probe_bytes);
	}
}

static void test_a_failed_read_is_not_the_end()
{
	ReadLog log;
	const Bytes mp3 = long_mp3(headerless_mp3());
	const auto stream = open_mp3(mp3, &log);
	read_frames(*stream, 1000);

	log.fail = true;
	EXPECT_EQ(failure_of([&] { read_to_end(*stream, 1000); }), "it could not be read");
	EXPECT_EQ(failure_of([&] { open_mp3(mp3, &log); }), "it could not be read");

	// dr_mp3 now takes the sound for ended, so the failure must be thrown again.
	log.fail = false;
	EXPECT_EQ(failure_of([&] { read_frames(*stream, 1000); }), "it could not be read");

	log.fail = false;
	const auto seeking = open_mp3(mp3, &log);
	log.fail = true;
	EXPECT_EQ(failure_of([&] { (void)seeking->SeekToFrame(1000); }), "it could not be read");
	EXPECT_EQ(failure_of([&] { seeking->CountTotalFrames(); }), "it could not be read");
}

int main()
{
	test_format();
	test_tagged_file_starts_and_ends_with_the_signal();
	test_read_size_does_not_change_the_samples();
	test_seeks_match_a_read_from_the_start();
	test_seek_past_the_end_stops_at_the_end();
	test_a_far_seek_is_scanned_for_in_short_steps();
	test_a_seek_behind_the_played_part_scans_nothing();
	test_the_table_of_another_file_is_not_used();
	test_a_seek_into_the_padding_is_past_the_end();
	test_plays_of_a_sound_share_the_scan();
	test_seek_to_the_start_reads_nothing();
	test_headerless_file_has_no_total_until_counted();
	test_an_empty_encoder_name_keeps_the_delay();
	test_trim_follows_the_tag_as_in_bass();
	test_short_tag_frame_is_not_played();
	test_a_tag_may_go_on_past_its_frame();
	test_junk_before_the_tag_changes_nothing();
	test_a_crc_does_not_move_the_tag();
	test_an_ape_tag_is_not_played();
	test_an_ape_tag_is_cut_as_in_bass();
	test_a_tag_with_a_wrong_byte_count_trims_nothing();
	test_old_lame_versions_may_have_a_larger_byte_count();
	test_truncated_file_ends_where_its_audio_does();
	test_a_cut_last_mp3_frame_takes_up_its_time();
	test_every_truncation_ends_cleanly();
	test_tag_frame_count_is_not_trusted();
	test_a_tag_without_a_frame_count_still_trims_the_end();
	test_long_padding_is_trimmed_from_the_real_end();
	test_the_count_is_what_reading_returns_before_long_junk();
	test_files_without_audio_are_refused();
	test_damaged_files_do_no_harm();
	test_damage_in_the_middle_does_not_end_the_sound();
	test_damage_costs_the_mp3_frames_whose_header_it_hits();
	test_mp3_frames_without_their_data_take_up_their_time();
	test_a_bad_side_info_takes_up_its_time();
	test_format_change_is_reported();
	test_opening_reads_only_the_front();
	test_a_failed_read_is_not_the_end();

	return 0;
}
