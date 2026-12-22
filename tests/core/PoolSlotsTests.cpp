// Command lists on several threads look elements up while another one grows the pool.
// A lookup that reads the tables during a resize reads freed memory,
// so this is meant to be run under -fsanitize=thread or address.
#include "Core/PoolIndex.h"
#include "tests/test_support.h"

#include <atomic>
#include <cstddef>
#include <thread>
#include <vector>

using namespace xxmi::core;

namespace {

constexpr size_t FIRST_SIZE = 2;
constexpr size_t LAST_SIZE = 2048;
constexpr size_t READER_COUNT = 3;
constexpr size_t REBUILD_COUNT = 2000;

struct Element {
	size_t number = 0;
};

using Slots = PoolSlots<Element>;

void grow(Slots &slots, const size_t size)
{
	slots.Locked([size](auto &tables) {
		tables.Resize(size);
		tables.index.Initialize(size);

		for (size_t i = 0; i < size; ++i)
			tables.elements[i].number = i + 1;
	});
}

void look_up_until(Slots &slots, const std::atomic<bool> &done)
{
	for (size_t id = 0; !done; ++id) {
		size_t index = 0;

		const Element element = slots.Locked([id, &index](auto &tables) {
			index = tables.index.GetElementIndex(static_cast<float>(id % LAST_SIZE), false, true, PoolIndexEnv());
			return tables.elements[index];
		});

		EXPECT_EQ(element.number, index + 1);
	}
}

// The timeout stands for the settings that a pool mirrors into its index: they belong to one size.
void rebuild(Slots &slots, const size_t size)
{
	slots.Rebuild(size, [size](auto &tables) {
		tables.index.ResetSlotMetadata();
		tables.index.index_type = PoolIndexType::FIFO;
		tables.index.expiration_timeout_frames = static_cast<unsigned>(size);
	});
}

void look_up_rebuilt_until(Slots &slots, const std::atomic<bool> &done)
{
	for (size_t id = 0; !done; ++id) {
		slots.Locked([id](auto &tables) {
			const size_t index = tables.index.GetElementIndex(static_cast<float>(id), false, true, PoolIndexEnv());

			EXPECT_TRUE(index < tables.size);
			EXPECT_EQ(tables.index.expiration_timeout_frames, tables.size);
		});
	}
}

template <typename Reader, typename Writer>
void read_while_writing(Slots &slots, Reader &&read_until, Writer &&write)
{
	std::atomic<bool> done = false;
	std::vector<std::thread> readers;

	for (size_t i = 0; i < READER_COUNT; ++i)
		readers.emplace_back(read_until, std::ref(slots), std::cref(done));

	write(slots);
	done = true;

	for (std::thread &reader : readers)
		reader.join();
}

void test_lookup_during_growth()
{
	Slots slots;
	slots.Locked([](auto &tables) { tables.index.index_type = PoolIndexType::FIFO; });
	grow(slots, FIRST_SIZE);

	read_while_writing(slots, look_up_until, [](Slots &growing) {
		for (size_t size = FIRST_SIZE + 1; size <= LAST_SIZE; ++size)
			grow(growing, size);
	});
}

void test_lookup_during_rebuild()
{
	Slots slots;
	rebuild(slots, FIRST_SIZE);

	read_while_writing(slots, look_up_rebuilt_until, [](Slots &rebuilt) {
		for (size_t i = 0; i < REBUILD_COUNT; ++i)
			rebuild(rebuilt, i % 2 ? FIRST_SIZE : LAST_SIZE);
	});
}

}

int main()
{
	test_lookup_during_growth();
	test_lookup_during_rebuild();

	return 0;
}
