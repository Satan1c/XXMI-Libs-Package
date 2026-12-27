// tests/core/WavStreamTests.cpp
#include "Core/Sound/WavAudio.h"
#include "Core/Sound/WavStream.h"
#include "tests/support/SoundBytes.h"
#include "tests/test_support.h"

using namespace xxmi::core;

static constexpr uint16_t pcm = 1;
static constexpr uint16_t ms_adpcm = 2;
static constexpr uint16_t ieee_float = 3;
static constexpr uint32_t rate = 48000;

static Bytes chunk(const char *tag, const Bytes &content, const uint32_t claimed_size)
{
	Bytes bytes;

	put_tag(bytes, tag);
	put32(bytes, claimed_size);
	append(bytes, content);

	if (content.size() & 1)
		bytes.push_back(0);

	return bytes;
}

static Bytes chunk(const char *tag, const Bytes &content)
{
	return chunk(tag, content, static_cast<uint32_t>(content.size()));
}

static Bytes fmt_content(const uint16_t format, const uint16_t channels, const uint16_t bits)
{
	Bytes bytes;
	const uint32_t block_align = channels * bits / 8;

	put16(bytes, format);
	put16(bytes, channels);
	put32(bytes, rate);
	put32(bytes, rate * block_align);
	put16(bytes, block_align);
	put16(bytes, bits);

	return bytes;
}

static Bytes extensible_fmt_content(const uint16_t format, const uint16_t channels, const uint16_t bits)
{
	Bytes bytes = fmt_content(0xfffe, channels, bits);

	put16(bytes, 22);   // Extension size
	put16(bytes, bits); // Valid bits
	put32(bytes, 0);    // Channel mask
	put16(bytes, format);
	append(bytes, {0, 0, 0, 0, 0x10, 0, 0x80, 0, 0, 0xaa, 0, 0x38, 0x9b, 0x71});

	return bytes;
}

static Bytes riff(const std::vector<Bytes> &chunks)
{
	Bytes bytes;

	put_tag(bytes, "RIFF");
	put32(bytes, 0);
	put_tag(bytes, "WAVE");

	for (const Bytes &content : chunks)
		append(bytes, content);

	return bytes;
}

// Every byte differs from its neighbours, so a read at the wrong place shows.
static Bytes make_samples(const size_t size)
{
	Bytes samples(size);

	for (size_t i = 0; i < size; i++)
		samples[i] = static_cast<uint8_t>(i * 7 + i / 251);

	return samples;
}

static std::unique_ptr<SoundStream> open_wav(const Bytes &wav, ReadLog *log = nullptr)
{
	return open_bytes(OpenWavStream, wav, log);
}

static std::string wav_failure(const Bytes &wav)
{
	return open_failure(OpenWavStream, wav);
}

static void check_format(const Bytes &fmt, const uint16_t channels, const uint16_t bits, const bool is_float)
{
	constexpr size_t frames = 1000;
	const Bytes samples = make_samples(frames * channels * bits / 8);
	const auto stream = open_wav(riff({chunk("fmt ", fmt), chunk("data", samples)}));

	EXPECT_EQ(stream->Format().sample_rate, rate);
	EXPECT_EQ(stream->Format().channels, channels);
	EXPECT_EQ(stream->Format().bits_per_sample, bits);
	EXPECT_EQ(stream->Format().is_float, is_float);
	EXPECT_EQ(stream->Format().BytesPerFrame(), channels * bits / 8u);
	EXPECT_EQ(known_total(*stream), frames);

	EXPECT_TRUE(read_to_end(*stream, 77) == samples);
	EXPECT_TRUE(read_frames(*stream, 77).empty());
}

static void test_formats_pass_through()
{
	for (const uint16_t channels : {1, 2, 6}) {
		for (const uint16_t bits : {8, 16, 24, 32}) {
			check_format(fmt_content(pcm, channels, bits), channels, bits, false);
			check_format(extensible_fmt_content(pcm, channels, bits), channels, bits, false);
		}

		check_format(fmt_content(ieee_float, channels, 32), channels, 32, true);
		check_format(extensible_fmt_content(ieee_float, channels, 32), channels, 32, true);
	}
}

static void test_seek_is_exact()
{
	constexpr uint64_t frames = 1000;
	const Bytes samples = make_samples(frames * 4);
	const auto stream = open_wav(riff({chunk("fmt ", fmt_content(pcm, 2, 16)), chunk("data", samples)}));

	for (const uint64_t frame : {500, 0, 999, 1, 998, 0})
		EXPECT_TRUE(seek_matches(*stream, samples, frame, 64));

	EXPECT_TRUE(stream->SeekToFrame(frames));
	EXPECT_TRUE(read_frames(*stream, 1).empty());

	EXPECT_FALSE(stream->SeekToFrame(frames + 1));
	EXPECT_TRUE(read_frames(*stream, 1).empty());
	EXPECT_FALSE(stream->SeekToFrame(std::numeric_limits<uint64_t>::max()));
	EXPECT_TRUE(read_frames(*stream, 1).empty());

	EXPECT_TRUE(seek_matches(*stream, samples, 10, 64));
}

static void test_counting_keeps_the_position()
{
	const Bytes samples = make_samples(1000 * 2);
	const auto stream = open_wav(riff({chunk("fmt ", fmt_content(pcm, 1, 16)), chunk("data", samples)}));

	read_frames(*stream, 100);
	EXPECT_EQ(stream->CountTotalFrames(), 1000u);
	EXPECT_TRUE(read_frames(*stream, 1000) == Bytes(samples.begin() + 200, samples.end()));
}

static void test_chunk_order_does_not_matter()
{
	const Bytes samples = make_samples(400);
	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 2, 16));
	const Bytes data = chunk("data", samples);
	const Bytes odd_junk = chunk("LIST", make_samples(33));

	for (const Bytes &wav : {riff({data, fmt}), riff({odd_junk, fmt, odd_junk, data, odd_junk}), riff({odd_junk, data, odd_junk, fmt})})
		EXPECT_TRUE(read_to_end(*open_wav(wav), 7) == samples);
}

static void test_data_ends_with_the_file()
{
	const Bytes samples = make_samples(402);
	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 2, 16));

	// 402 bytes hold 100 whole frames, and the half frame after them is dropped.
	const Bytes whole_frames(samples.begin(), samples.begin() + 400);

	for (const uint32_t claimed_size : {402u, 4000u, 0x7fffffffu, 0xfffffffeu, 0xffffffffu}) {
		const auto stream = open_wav(riff({fmt, chunk("data", samples, claimed_size)}));

		EXPECT_EQ(known_total(*stream), 100u);
		EXPECT_TRUE(read_to_end(*stream, 64) == whole_frames);
	}
}

static void test_every_truncation_ends_cleanly()
{
	const Bytes wav = riff({chunk("LIST", make_samples(9)), chunk("fmt ", extensible_fmt_content(pcm, 2, 16)), chunk("data", make_samples(40))});

	for (size_t size = 0; size < wav.size(); size++) {
		const Bytes cut(wav.begin(), wav.begin() + size);
		const bool holds_a_frame = size >= wav.size() - 36;

		EXPECT_EQ(wav_failure(cut).empty(), holds_a_frame);

		if (holds_a_frame)
			EXPECT_EQ(read_to_end(*open_wav(cut), 3).size(), (size - (wav.size() - 40)) / 4 * 4);
	}
}

static void test_damaged_headers_are_refused()
{
	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 2, 16));
	const Bytes data = chunk("data", make_samples(400));

	EXPECT_EQ(wav_failure({}), "it is too short to hold a wav header");
	EXPECT_EQ(wav_failure(Bytes(64, 0)), "it is not a RIFF WAVE file - convert it to MP3 or WAV");
	EXPECT_EQ(wav_failure({'I', 'D', '3', 4, 0, 0, 0, 0, 0, 0, 0, 0}), "it is not a RIFF WAVE file, it looks like an MP3 - rename it to .mp3");
	EXPECT_EQ(wav_failure({'O', 'g', 'g', 'S', 0, 0, 0, 0, 0, 0, 0, 0}), "it is not a RIFF WAVE file, it looks like an Ogg - convert it to MP3 or WAV");
	EXPECT_EQ(wav_failure(riff({})), "it has no fmt chunk");
	EXPECT_EQ(wav_failure(riff({data})), "it has no fmt chunk");
	EXPECT_EQ(wav_failure(riff({fmt})), "it has no data chunk");
	EXPECT_EQ(wav_failure(riff({fmt, chunk("data", {})})), "it holds no complete audio");
	EXPECT_EQ(wav_failure(riff({fmt, chunk("data", {1, 2, 3})})), "it holds no complete audio");
	EXPECT_EQ(wav_failure(riff({chunk("junk", {}, 0xffffffffu), fmt, data})), "it has no fmt chunk");
	EXPECT_EQ(wav_failure(riff({chunk("fmt ", make_samples(14)), data})), "its fmt chunk is cut short");
	EXPECT_EQ(wav_failure(riff({chunk("fmt ", fmt_content(0xfffe, 2, 16)), data})),
		"its extensible fmt chunk is cut short or names no format");
	EXPECT_EQ(wav_failure(riff({chunk("fmt ", fmt_content(pcm, 0, 16)), data})),
		"its wav header has a bad channel count or sample rate");

	Bytes wrong_block_align = fmt_content(pcm, 2, 16);
	wrong_block_align[12] = 3;
	EXPECT_EQ(wav_failure(riff({chunk("fmt ", wrong_block_align), data})),
		"its wav header has a block size that does not match its channels and bits");
}

static void test_a_file_of_empty_chunks_is_refused()
{
	EXPECT_EQ(wav_failure(riff(std::vector<Bytes>(5000, chunk("junk", {})))), "it has too many chunks before its audio");
}

static void test_other_codecs_are_refused()
{
	const Bytes data = chunk("data", make_samples(400));
	const auto failure = [&](const Bytes &fmt) { return wav_failure(riff({chunk("fmt ", fmt), data})); };

	EXPECT_EQ(failure(fmt_content(ms_adpcm, 2, 4)), "it holds MS ADPCM data, which cannot be streamed - convert it to 16-bit PCM");
	EXPECT_EQ(failure(extensible_fmt_content(0x55, 2, 16)), "it holds MP3 data, which cannot be streamed - convert it to 16-bit PCM");
	EXPECT_EQ(failure(fmt_content(0x1234, 2, 16)), "its format tag is 4660, which cannot be streamed - convert it to 16-bit PCM");
	EXPECT_EQ(failure(fmt_content(pcm, 2, 12)), "it holds PCM data of 12 bits, which cannot be streamed - convert it to 16-bit PCM");
	EXPECT_EQ(failure(fmt_content(ieee_float, 2, 64)),
		"it holds IEEE float data of 64 bits, which cannot be streamed - convert it to 16-bit PCM");
}

static void test_opening_reads_only_headers()
{
	const Bytes fmt = chunk("fmt ", extensible_fmt_content(pcm, 2, 16));
	const Bytes list = chunk("LIST", make_samples(100000));
	const Bytes data = chunk("data", make_samples(400000));

	// The RIFF header, the headers of 3 chunks and the 28 bytes needed of the fmt chunk.
	constexpr size_t header_bytes = 12 + 3 * 8 + 28;

	for (const Bytes &wav : {riff({list, fmt, data}), riff({data, list, fmt})}) {
		ReadLog log;
		const auto stream = open_wav(wav, &log);

		EXPECT_EQ(log.bytes_read, header_bytes);

		EXPECT_TRUE(stream->SeekToFrame(50000));
		EXPECT_EQ(log.bytes_read, header_bytes);

		read_frames(*stream, 10);
		EXPECT_EQ(log.bytes_read, header_bytes + 40);
	}
}

static void test_a_failed_read_is_not_the_end()
{
	ReadLog log;
	const Bytes wav = riff({chunk("fmt ", fmt_content(pcm, 2, 16)), chunk("data", make_samples(400))});
	const auto stream = open_wav(wav, &log);

	log.fail = true;
	EXPECT_EQ(failure_of([&] { read_frames(*stream, 10); }), "it could not be read");
	EXPECT_EQ(failure_of([&] { open_wav(wav, &log); }), "it could not be read");
}

static Bytes wsmp_content(const std::vector<LoopRegion> &loops, const uint32_t type)
{
	Bytes bytes;

	put32(bytes, 20); // Header size
	put32(bytes, 0);  // Unity note and fine tune
	put32(bytes, 0);  // Gain
	put32(bytes, 0);  // Options
	put32(bytes, static_cast<uint32_t>(loops.size()));

	for (const LoopRegion &loop : loops) {
		put32(bytes, 16);
		put32(bytes, type);
		put32(bytes, loop.begin);
		put32(bytes, loop.length);
	}

	return bytes;
}

static Bytes smpl_content(const std::vector<LoopRegion> &loops, const uint32_t type)
{
	Bytes bytes(28, 0);

	put32(bytes, static_cast<uint32_t>(loops.size()));
	put32(bytes, 0);

	for (const LoopRegion &loop : loops) {
		put32(bytes, 0); // Cue point
		put32(bytes, type);
		put32(bytes, loop.begin);
		put32(bytes, loop.begin + loop.length - 1);
		put32(bytes, 0); // Fraction
		put32(bytes, 0); // Play count
	}

	return bytes;
}

static void check_loop_region(const std::vector<Bytes> &extra_chunks, const LoopRegion expected)
{
	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 1, 16));
	const Bytes data = chunk("data", make_samples(400));
	std::vector<Bytes> before = extra_chunks;
	std::vector<Bytes> after = {fmt, data};

	before.insert(before.end(), {fmt, data});
	after.insert(after.end(), extra_chunks.begin(), extra_chunks.end());

	for (const auto &chunks : {before, after}) {
		const LoopRegion region = open_wav(riff(chunks))->FileLoopRegion();

		EXPECT_EQ(region.begin, expected.begin);
		EXPECT_EQ(region.length, expected.length);
	}
}

static void test_loop_regions()
{
	const Bytes smpl = chunk("smpl", smpl_content({{10, 50}, {1, 2}}, 0));
	const Bytes wsmp = chunk("wsmp", wsmp_content({{20, 30}}, 0));

	check_loop_region({}, {0, 0});
	check_loop_region({smpl}, {10, 50});
	check_loop_region({wsmp}, {20, 30});
	check_loop_region({smpl, wsmp}, {20, 30});

	// A release loop counts in wsmp, and a backward one in neither.
	check_loop_region({chunk("wsmp", wsmp_content({{20, 30}}, 1))}, {20, 30});
	check_loop_region({chunk("wsmp", wsmp_content({{20, 30}}, 2)), smpl}, {10, 50});
	check_loop_region({chunk("smpl", smpl_content({{10, 50}}, 2))}, {0, 0});
}

static void test_damaged_loop_chunks_name_no_region()
{
	const Bytes smpl = smpl_content({{10, 50}}, 0);
	const Bytes wsmp = wsmp_content({{20, 30}}, 0);

	for (const size_t cut : {size_t{0}, size_t{12}, size_t{20}}) {
		check_loop_region({chunk("smpl", Bytes(smpl.begin(), smpl.begin() + cut))}, {0, 0});
		check_loop_region({chunk("wsmp", Bytes(wsmp.begin(), wsmp.begin() + cut))}, {0, 0});
	}

	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 1, 16));
	const Bytes data = chunk("data", make_samples(400));
	const Bytes past_the_file = chunk("smpl", smpl, static_cast<uint32_t>(smpl.size() + 2));

	EXPECT_EQ(open_wav(riff({fmt, data, past_the_file}))->FileLoopRegion().length, 0u);
}

static WavAudio find_audio(const Bytes &wav, ReadLog *log)
{
	MemoryBytes bytes(wav, log);

	return FindWavAudio(bytes);
}

static std::string audio_failure(const Bytes &wav)
{
	ReadLog log;

	return failure_of([&] { find_audio(wav, &log); });
}

static Bytes adpcm_fmt_content(const uint16_t claimed_extension)
{
	Bytes bytes = fmt_content(ms_adpcm, 2, 4);

	put16(bytes, claimed_extension);
	bytes.resize(bytes.size() + 32);

	return bytes;
}

static void test_audio_is_found_without_reading_it()
{
	const Bytes samples = make_samples(100000);
	const Bytes fmt = fmt_content(pcm, 2, 16);
	const Bytes wav = riff({chunk("LIST", make_samples(7)), chunk("fmt ", fmt), chunk("data", samples)});

	ReadLog log;
	const WavAudio audio = find_audio(wav, &log);

	EXPECT_TRUE(Bytes(wav.begin() + audio.format.offset, wav.begin() + audio.format.offset + audio.format.bytes) == fmt);
	EXPECT_TRUE(Bytes(wav.begin() + audio.samples.offset, wav.begin() + audio.samples.offset + audio.samples.bytes) == samples);
	EXPECT_TRUE(log.bytes_read < 200);
}

static void test_audio_formats()
{
	const Bytes data = chunk("data", make_samples(400));

	for (const Bytes &fmt : {fmt_content(pcm, 1, 8), fmt_content(ieee_float, 2, 32), extensible_fmt_content(pcm, 2, 24), adpcm_fmt_content(32)})
		EXPECT_EQ(audio_failure(riff({chunk("fmt ", fmt), data})), "");

	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", fmt_content(0x55, 2, 16)), data})).empty());
	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", extensible_fmt_content(0x55, 2, 16)), data})).empty());
	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", fmt_content(pcm, 0, 16)), data})).empty());
}

// XAudio2 would read as far as the extension claims to go.
static void test_a_format_extension_past_its_chunk_is_refused()
{
	const Bytes data = chunk("data", make_samples(400));

	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", adpcm_fmt_content(33)), data})).empty());
	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", adpcm_fmt_content(0)), data})).empty());
	EXPECT_FALSE(audio_failure(riff({chunk("fmt ", fmt_content(ms_adpcm, 2, 4)), data})).empty());
}

static void test_incomplete_audio_is_refused()
{
	const Bytes fmt = chunk("fmt ", fmt_content(pcm, 2, 16));
	const Bytes samples = make_samples(400);
	const Bytes wav = riff({fmt, chunk("data", samples)});

	EXPECT_FALSE(audio_failure(riff({fmt})).empty());
	EXPECT_FALSE(audio_failure(riff({fmt, chunk("data", {})})).empty());
	EXPECT_FALSE(audio_failure(riff({fmt, chunk("data", samples, 402)})).empty());
	EXPECT_FALSE(audio_failure(riff({chunk("data", samples)})).empty());

	for (size_t size = 0; size < wav.size(); size++)
		EXPECT_FALSE(audio_failure(Bytes(wav.begin(), wav.begin() + size)).empty());
}

int main()
{
	test_formats_pass_through();
	test_seek_is_exact();
	test_counting_keeps_the_position();
	test_chunk_order_does_not_matter();
	test_data_ends_with_the_file();
	test_every_truncation_ends_cleanly();
	test_damaged_headers_are_refused();
	test_a_file_of_empty_chunks_is_refused();
	test_other_codecs_are_refused();
	test_opening_reads_only_headers();
	test_a_failed_read_is_not_the_end();
	test_loop_regions();
	test_damaged_loop_chunks_name_no_region();
	test_audio_is_found_without_reading_it();
	test_audio_formats();
	test_a_format_extension_past_its_chunk_is_refused();
	test_incomplete_audio_is_refused();

	return 0;
}
