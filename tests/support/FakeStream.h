#pragma once

// A sound file made of numbers: every sample is the index of its frame,
// so what was read shows which frames it is, and in what order.

#include "Core/Sound/SoundStream.h"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <functional>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

// One frame per millisecond, so that offsets, positions and frames are the same numbers.
constexpr uint32_t fake_rate = 1000;

using Frames = std::vector<uint32_t>;

inline Frames frame_range(const uint32_t begin, const uint32_t end)
{
	Frames frames(end - begin);
	std::iota(frames.begin(), frames.end(), begin);
	return frames;
}

inline Frames join(const std::vector<Frames> &parts)
{
	Frames joined;

	for (const Frames &part : parts)
		joined.insert(joined.end(), part.begin(), part.end());

	return joined;
}

struct FakeFile {
	uint32_t frames = 0;
	bool header_gives_length = true;
	std::optional<uint32_t> failing_frame = {};
	xxmi::core::LoopRegion loop_region = {};
	std::function<void()> on_read = {}; // Runs in every read, to act in the middle of a load
	int scan_steps = 0; // That a seek to a frame other than 0 needs before it is ready
	xxmi::core::SoundStreamFormat format = {.sample_rate = fake_rate, .channels = 1, .bits_per_sample = 32, .is_float = false}; // 4 bytes per frame
};

class FakeStream final : public xxmi::core::SoundStream {
public:
	static inline std::atomic<int> live = 0;

	explicit FakeStream(FakeFile file) : file(std::move(file))
	{
		live++;
	}

	~FakeStream() override
	{
		live--;
	}

	[[nodiscard]] const xxmi::core::SoundStreamFormat &Format() const override
	{
		return file.format;
	}

	[[nodiscard]] std::optional<uint64_t> TotalFrames() const override
	{
		return file.header_gives_length ? std::optional<uint64_t>(file.frames) : std::nullopt;
	}

	uint64_t CountTotalFrames() override
	{
		return file.frames;
	}

	size_t Read(void *buffer, const size_t frames) override
	{
		if (file.on_read)
			file.on_read();

		const auto count = static_cast<uint32_t>(std::min<size_t>(frames, file.frames - position));

		if (file.failing_frame && position + count > *file.failing_frame)
			throw std::runtime_error("the disk is gone");

		const Frames samples = frame_range(position, position + count);
		std::memcpy(buffer, samples.data(), count * sizeof(uint32_t));
		position += count;

		return count;
	}

	[[nodiscard]] bool SeekToFrame(const uint64_t frame) override
	{
		position = static_cast<uint32_t>(std::min<uint64_t>(frame, file.frames));
		return frame <= file.frames;
	}

	[[nodiscard]] bool PrepareSeek(const uint64_t frame) override
	{
		return !frame || file.scan_steps-- <= 0;
	}

	xxmi::core::LoopRegion FileLoopRegion() override
	{
		return file.loop_region;
	}

private:
	FakeFile file;
	uint32_t position = 0;
};
