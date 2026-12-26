// The buffer writes a deferred context records for its command list.
#include "Core/BufferWriteList.h"
#include "tests/test_support.h"

using namespace xxmi;

int main()
{
	int buffers[3] = {};
	void *const first = &buffers[0];
	void *const second = &buffers[1];
	void *const third = &buffers[2];

	// Each buffer is listed once, in address order:
	{
		BufferWriteList list;
		EXPECT_TRUE(list.Empty());

		list.Add(third);
		list.Add(first, 7);
		list.Add(second);
		list.Add(third);

		EXPECT_FALSE(list.Empty());
		EXPECT_EQ(list.Writes().size(), 3u);
		EXPECT_TRUE(list.Writes()[0].buffer == first);
		EXPECT_TRUE(list.Writes()[1].buffer == second);
		EXPECT_TRUE(list.Writes()[2].buffer == third);
		EXPECT_EQ(list.Writes()[0].data_version, 7u);
		EXPECT_EQ(list.Writes()[1].data_version, 0u);
	}

	// A write without cached data after one that has it leaves nothing to keep, and the other way round:
	{
		BufferWriteList list;

		list.Add(first, 7);
		list.Add(first);
		EXPECT_EQ(list.Writes()[0].data_version, 0u);

		list.Add(first, 9);
		EXPECT_EQ(list.Writes().size(), 1u);
		EXPECT_EQ(list.Writes()[0].data_version, 9u);
	}

	// Clearing empties the list but keeps its memory for the next command list:
	{
		BufferWriteList list;

		list.Add(first);
		list.Add(second);
		const size_t capacity = list.Writes().capacity();

		list.Clear();
		EXPECT_TRUE(list.Empty());
		EXPECT_EQ(list.Writes().capacity(), capacity);
	}

	return 0;
}
