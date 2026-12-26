#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

// The buffers that the commands recorded on a deferred context write once their command list runs.

namespace xxmi {

struct BufferWrite {
	// Not owned: only identifies the buffer, and must not be dereferenced.
	void *buffer = nullptr;

	// The version of the cached data that holds what this write leaves in the buffer, or 0 when none does.
	uint64_t data_version = 0;
};

class BufferWriteList
{
public:
	// Lists each buffer once. Its last write decides whether any cached data matches it.
	void Add(void *buffer, const uint64_t data_version = 0)
	{
		const auto it = std::ranges::lower_bound(writes, buffer, std::ranges::less{}, &BufferWrite::buffer);

		if (it != writes.end() && it->buffer == buffer)
			it->data_version = data_version;
		else
			writes.insert(it, BufferWrite{ buffer, data_version });
	}

	[[nodiscard]] bool Empty() const { return writes.empty(); }

	[[nodiscard]] const std::vector<BufferWrite> &Writes() const { return writes; }

	// Keeps the memory, so recording the next command list rarely allocates.
	void Clear() { writes.clear(); }

private:
	// Sorted by address
	std::vector<BufferWrite> writes;
};

} // namespace xxmi
