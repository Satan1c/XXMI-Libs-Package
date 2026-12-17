// tests/core/SlotCacheStateTests.cpp
#include "../../Core/SlotCacheState.h"
#include "tests/test_support.h"

#include <cstdint>

using namespace xxmi;

namespace {
// A trivial slot type (an opaque id) with a pointer-style policy:
struct FakeSlot {
	uint32_t id = 0;
	bool operator==(const FakeSlot &o) const { return id == o.id; }
};

struct FakePolicy {
	static void assign(FakeSlot &dst, const FakeSlot &src) { dst = src; }
	static bool same(const FakeSlot &a, const FakeSlot &b) { return a == b; }
};
}

int main()
{
	// Window validity (pure math, SlotCache.cpp:151-154):
	// D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT is 4096 (d3d11.h, verified);
	// the extraction takes it as the max_elements parameter:
	constexpr uint32_t MAX_CB = 4096;
	EXPECT_TRUE(ValidConstantBufferWindow(0, 16, MAX_CB));   // whole first 16
	EXPECT_TRUE(ValidConstantBufferWindow(16, 16, MAX_CB));  // second window
	EXPECT_FALSE(ValidConstantBufferWindow(1, 16, MAX_CB));  // first not %16
	EXPECT_FALSE(ValidConstantBufferWindow(0, 17, MAX_CB));  // count not %16
	EXPECT_FALSE(ValidConstantBufferWindow(0, 0, MAX_CB));   // zero count
	EXPECT_FALSE(ValidConstantBufferWindow(0, MAX_CB + 16, MAX_CB)); // over the max

	// set_current marks dirty when the context is not known:
	{
		SlotTable<FakeSlot, 4, FakePolicy> table;
		const FakeSlot v{ 7 };
		table.set_current(0, v);
		EXPECT_TRUE(table.has(0));
		EXPECT_FALSE(table.known(0));
		EXPECT_TRUE(table.dirty(0)); // not known -> dirty
		EXPECT_EQ(table.current(0).id, (uint32_t)7);
	}

	// set_current is clean when the context already holds the same value:
	{
		SlotTable<FakeSlot, 4, FakePolicy> table;
		const FakeSlot v{ 7 };
		table.set_both(0, v);              // context known to hold 7
		table.set_current(0, FakeSlot{ 7 }); // same value
		EXPECT_TRUE(table.has(0));
		EXPECT_TRUE(table.known(0));
		EXPECT_FALSE(table.dirty(0));      // known + same -> clean
	}

	// set_current is dirty when the context holds a DIFFERENT value:
	{
		SlotTable<FakeSlot, 4, FakePolicy> table;
		table.set_both(0, FakeSlot{ 7 });
		table.set_current(0, FakeSlot{ 8 }); // different
		EXPECT_TRUE(table.dirty(0));
	}

	// set_both marks both sides and clears dirty:
	{
		SlotTable<FakeSlot, 4, FakePolicy> table;
		table.set_current(1, FakeSlot{ 3 }); // dirty
		table.set_both(1, FakeSlot{ 3 });    // read back
		EXPECT_TRUE(table.has(1));
		EXPECT_TRUE(table.known(1));
		EXPECT_FALSE(table.dirty(1));
	}

	// clear_dirty / clear_known:
	{
		SlotTable<FakeSlot, 4, FakePolicy> table;
		table.set_current(2, FakeSlot{ 1 });
		EXPECT_TRUE(table.dirty(2));
		table.clear_dirty();
		EXPECT_FALSE(table.dirty(2));
	}

	return 0;
}
