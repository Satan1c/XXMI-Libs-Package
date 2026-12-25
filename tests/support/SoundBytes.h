#pragma once

// Sound files built in memory, and a byte source that counts and breaks reads.

#include "Core/Sound/ByteSource.h"
#include "Core/Sound/SoundStream.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using Bytes = std::vector<uint8_t>;

inline void append(Bytes &bytes, const Bytes &more)
{
	bytes.insert(bytes.end(), more.begin(), more.end());
}

inline void put16(Bytes &bytes, const uint32_t value)
{
	bytes.push_back(static_cast<uint8_t>(value));
	bytes.push_back(static_cast<uint8_t>(value >> 8));
}

inline void put32(Bytes &bytes, const uint32_t value)
{
	put16(bytes, value);
	put16(bytes, value >> 16);
}

inline void put_tag(Bytes &bytes, const char *tag)
{
	bytes.insert(bytes.end(), tag, tag + 4);
}

// Outlives the stream that owns the source.
struct ReadLog {
	size_t bytes_read = 0;
	bool fail = false;
};

class MemoryBytes final : public xxmi::core::ByteSource {
public:
	MemoryBytes(Bytes bytes, ReadLog *log) : content(std::move(bytes)), log(log) {}

	[[nodiscard]] uint64_t Size() const override
	{
		return content.size();
	}

	size_t ReadAt(const uint64_t offset, void *buffer, const size_t bytes) override
	{
		if (log->fail)
			throw std::runtime_error("it could not be read");

		if (offset >= content.size())
			return 0;

		const size_t count = std::min(bytes, content.size() - static_cast<size_t>(offset));

		std::memcpy(buffer, content.data() + offset, count);
		log->bytes_read += count;

		return count;
	}

private:
	Bytes content;
	ReadLog *log;
};

using OpenStream = std::unique_ptr<xxmi::core::SoundStream> (*)(std::unique_ptr<xxmi::core::ByteSource>);

inline std::unique_ptr<xxmi::core::SoundStream> open_bytes(const OpenStream open, const Bytes &bytes, ReadLog *log = nullptr)
{
	static ReadLog unused_log;
	return open(std::make_unique<MemoryBytes>(bytes, log ? log : &unused_log));
}

// The reason the call throws, or nothing if it does not throw.
template <typename Call>
std::string failure_of(const Call &call)
{
	try {
		call();
	} catch (const std::exception &error) {
		return error.what();
	}

	return {};
}

inline std::string open_failure(const OpenStream open, const Bytes &bytes)
{
	return failure_of([&] { open_bytes(open, bytes); });
}

inline uint64_t known_total(const xxmi::core::SoundStream &stream)
{
	return stream.TotalFrames().value();
}

inline Bytes read_frames(xxmi::core::SoundStream &stream, const size_t frames)
{
	const size_t frame_bytes = stream.Format().BytesPerFrame();
	Bytes pcm(frames * frame_bytes);

	pcm.resize(stream.Read(pcm.data(), frames) * frame_bytes);
	return pcm;
}

inline Bytes read_to_end(xxmi::core::SoundStream &stream, const size_t frames_per_read)
{
	Bytes pcm;

	for (;;) {
		const Bytes piece = read_frames(stream, frames_per_read);

		if (piece.empty())
			return pcm;

		append(pcm, piece);
	}
}

// Whether a read after a seek returns what a read from the start has there.
inline bool seek_matches(xxmi::core::SoundStream &stream, const Bytes &whole, const uint64_t frame, const size_t frames)
{
	const size_t frame_bytes = stream.Format().BytesPerFrame();
	const size_t begin = static_cast<size_t>(frame) * frame_bytes;
	const size_t end = std::min(whole.size(), begin + frames * frame_bytes);

	return stream.SeekToFrame(frame) &&
		read_frames(stream, frames) == Bytes(whole.begin() + begin, whole.begin() + end);
}
