#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>

// The order of the pending copies in a ring of readback buffers. The buffers themselves belong to the backend.

namespace xxmi {

// Fixed when the copy is recorded, because the expressions behind it may give other results once the data arrives.
struct ReadbackRequest {
	uint32_t value_count = 0;
	uint32_t value_offset = 0; // In bytes, from the start of the copy
	float target_index = 0;
};

enum class ReadbackPoll {
	READY,
	PENDING,
	FAILED,
};

class ReadbackRing
{
public:
	static constexpr unsigned SLOT_COUNT = 6;

	// The slot for the next copy, or nothing while every slot is pending.
	[[nodiscard]] std::optional<unsigned> FreeSlot() const
	{
		if (pending == SLOT_COUNT)
			return std::nullopt;

		return SlotOfAge(pending);
	}

	// Each slot grows on its own once it is free, so copies pending in smaller buffers are not lost.
	[[nodiscard]] bool NeedsBuffer(const unsigned slot, const uint32_t size) const
	{
		return capacities[slot] < size;
	}

	void SetCapacity(const unsigned slot, const uint32_t size)
	{
		capacities[slot] = size;
	}

	// The copy went into FreeSlot(), which must not have been empty.
	void Push(const ReadbackRequest &request)
	{
		requests[SlotOfAge(pending)] = request;
		pending++;
	}

	// Calls try_read(slot, request) from the newest pending copy to the oldest, until one is not PENDING.
	// A READY copy is retired together with every older one, so results never go back in time.
	template <typename TryRead>
	ReadbackPoll Poll(TryRead &&try_read)
	{
		for (unsigned age = pending; age-- > 0;) {
			const unsigned slot = SlotOfAge(age);
			const ReadbackPoll result = try_read(slot, requests[slot]);

			if (result == ReadbackPoll::PENDING)
				continue;

			if (result == ReadbackPoll::READY)
				RetireThrough(age);

			return result;
		}

		return ReadbackPoll::PENDING;
	}

	void Clear()
	{
		*this = {};
	}

private:
	// Age 0 is the oldest pending copy.
	[[nodiscard]] unsigned SlotOfAge(const unsigned age) const
	{
		return (oldest + age) % SLOT_COUNT;
	}

	void RetireThrough(const unsigned age)
	{
		oldest = SlotOfAge(age + 1);
		pending -= age + 1;
	}

	std::array<ReadbackRequest, SLOT_COUNT> requests = {};
	std::array<uint32_t, SLOT_COUNT> capacities = {};
	unsigned oldest = 0;
	unsigned pending = 0;
};

// The rings made on one immediate context, each found by the command that made it.
// The commands own the rings, so a config reload releases them;
// the context drops their buffers when it is destroyed, because those keep its device alive.
// Not locked: only the thread that runs the context's commands uses it.
template <typename Ring>
class ContextRings
{
public:
	// A new command may get the address of a destroyed one, but the ring of that one is gone too.
	[[nodiscard]] std::shared_ptr<Ring> Find(const void *command) const
	{
		const auto entry = rings.find(command);

		return entry == rings.end() ? nullptr : entry->second.lock();
	}

	void Add(const void *command, const std::shared_ptr<Ring> &ring)
	{
		std::erase_if(rings, [](const auto &entry) { return entry.second.expired(); });

		rings.insert_or_assign(command, ring);
	}

	void DropAll()
	{
		for (const auto &entry : rings) {
			if (const std::shared_ptr<Ring> ring = entry.second.lock())
				ring->Drop();
		}

		rings.clear();
	}

	[[nodiscard]] size_t Size() const { return rings.size(); }

private:
	std::unordered_map<const void *, std::weak_ptr<Ring>> rings;
};

}
