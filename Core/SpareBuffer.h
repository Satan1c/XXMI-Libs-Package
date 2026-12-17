#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <memory>

namespace xxmi {

struct FreeDeleter {
	void operator()(void *p) const { free(p); }
};

// Deleter for malloc'd snapshot buffers that can hand their memory over.
// Setting released stops it freeing a buffer that was moved to a SpareBuffer.
struct DataCacheDeleter {
	size_t capacity = 0;
	bool released = false;

	void operator()(void *p) const
	{
		if (!released)
			free(p);
	}
};

// One malloc'd buffer kept for reuse instead of a free and a malloc per use.
// Not thread safe: the owner guards it like the data it sits next to.
class SpareBuffer {
public:
	// Detaches the buffer if it holds at least size bytes. The caller owns it.
	uint8_t *Take(const size_t size)
	{
		if (!mBuffer || mCapacity < size)
			return nullptr;

		mCapacity = 0;
		return mBuffer.release();
	}

	// Takes ownership of buf, which must be malloc'd with capacity bytes.
	// Keeps the larger of buf and the current spare, freeing the other.
	void Give(uint8_t *buf, const size_t capacity)
	{
		if (!buf)
			return;

		if (mBuffer && mCapacity >= capacity) {
			free(buf);
			return;
		}

		mBuffer.reset(buf);
		mCapacity = capacity;
	}

	// Moves a snapshot's buffer here when nothing else shares it.
	// Shared snapshots (use_count > 1) and buffers not made with DataCacheDeleter are left alone.
	void Recycle(const std::shared_ptr<uint8_t[]> &snapshot)
	{
		DataCacheDeleter *deleter = std::get_deleter<DataCacheDeleter>(snapshot);

		if (!deleter || snapshot.use_count() != 1)
			return;

		deleter->released = true;
		Give(snapshot.get(), deleter->capacity);
	}

private:
	std::unique_ptr<uint8_t, FreeDeleter> mBuffer;
	size_t mCapacity = 0;
};

} // namespace xxmi
