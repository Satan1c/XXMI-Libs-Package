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

}

int main()
{
	Slots slots;
	slots.Locked([](auto &tables) { tables.index.index_type = PoolIndexType::FIFO; });
	grow(slots, FIRST_SIZE);

	std::atomic<bool> done = false;
	std::vector<std::thread> readers;

	for (size_t i = 0; i < READER_COUNT; ++i)
		readers.emplace_back(look_up_until, std::ref(slots), std::cref(done));

	for (size_t size = FIRST_SIZE + 1; size <= LAST_SIZE; ++size)
		grow(slots, size);

	done = true;

	for (std::thread &reader : readers)
		reader.join();

	return 0;
}
