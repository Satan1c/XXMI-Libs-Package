// Accesses to elements of static pools:
// the index is resolved while parsing, so commands report them through RecordStaticAccess.
// The same steps through GetElementIndex pin what ring pools do.
#include "Core/PoolIndex.h"
#include "tests/test_support.h"

#include <cstddef>
#include <vector>

using namespace xxmi::core;

namespace {

constexpr unsigned TIMEOUT_FRAMES = 10;

struct StaticPool {
	PoolIndex index;
	std::vector<size_t> reset_elements;

	explicit StaticPool(const unsigned timeout_frames = TIMEOUT_FRAMES)
	{
		index.index_type = PoolIndexType::STATIC;
		index.expiration_timeout_frames = timeout_frames;
		index.reset_expired_elements = true;
		index.reset_element = [this](const size_t element) { reset_elements.push_back(element); };
		index.Initialize(4);
	}

	bool Write(const size_t element, const unsigned frame_no) { return index.RecordStaticAccess(element, true, {frame_no}); }
	bool Read(const size_t element, const unsigned frame_no) { return index.RecordStaticAccess(element, false, {frame_no}); }

	unsigned LastFrame(const size_t element, const unsigned frame_no)
	{
		return index.GetLastUpdateFrame(static_cast<float>(element), true, {frame_no});
	}
};

}

static void TestWriteRenews()
{
	StaticPool pool;

	EXPECT_TRUE(pool.Write(0, 5));
	EXPECT_EQ(pool.LastFrame(0, 5), 5u);

	EXPECT_TRUE(pool.Write(0, 12));
	EXPECT_EQ(pool.LastFrame(0, 12), 12u);

	// Element 0 expires 10 frames after its last write, not after its first:
	EXPECT_EQ(pool.LastFrame(0, 22), 12u);
	EXPECT_TRUE(pool.reset_elements.empty());
	EXPECT_EQ(pool.LastFrame(0, 23), NO_UPDATE_FRAME);
	EXPECT_TRUE(pool.reset_elements == std::vector<size_t>{0});
}

static void TestUnwrittenElement()
{
	StaticPool pool;

	EXPECT_EQ(pool.LastFrame(1, 5), NO_UPDATE_FRAME);

	pool.Write(0, 100);
	pool.Write(0, 200);

	EXPECT_EQ(pool.LastFrame(1, 200), NO_UPDATE_FRAME);
	EXPECT_TRUE(pool.reset_elements == std::vector<size_t>{0});
}

static void TestWriteAfterExpiry()
{
	StaticPool pool;

	pool.Write(2, 5);
	EXPECT_EQ(pool.LastFrame(2, 50), NO_UPDATE_FRAME);

	pool.Write(2, 50);
	EXPECT_EQ(pool.LastFrame(2, 60), 50u);
	EXPECT_EQ(pool.reset_elements.size(), 1u);

	EXPECT_EQ(pool.LastFrame(2, 61), NO_UPDATE_FRAME);
	EXPECT_EQ(pool.reset_elements.size(), 2u);
}

static void TestReads()
{
	StaticPool pool;

	pool.Write(0, 5);
	EXPECT_FALSE(pool.Read(0, 9));
	EXPECT_EQ(pool.LastFrame(0, 9), 5u);

	// A read does not run the expiration check either:
	EXPECT_FALSE(pool.Read(0, 50));
	EXPECT_TRUE(pool.reset_elements.empty());

	StaticPool refreshed;
	refreshed.index.read_refreshes_expiration = true;

	refreshed.Write(0, 5);
	EXPECT_TRUE(refreshed.Read(0, 9));
	EXPECT_EQ(refreshed.LastFrame(0, 9), 9u);
}

static void TestWithoutExpiration()
{
	StaticPool pool(UINT32_MAX);

	// An assignment can still switch the element between resource and variable:
	EXPECT_TRUE(pool.Write(0, 5));
	EXPECT_TRUE(pool.Write(1, 5000));
	EXPECT_FALSE(pool.Read(0, 5000));

	EXPECT_EQ(pool.LastFrame(0, 5000), NO_UPDATE_FRAME);
	EXPECT_TRUE(pool.reset_elements.empty());
}

// "PoolFoo = copy_desc PoolBar" can shrink a pool below an index that was resolved before:
static void TestElementOutsidePool()
{
	StaticPool pool;
	pool.index.Initialize(2);

	EXPECT_FALSE(pool.Write(3, 5));
	EXPECT_EQ(pool.LastFrame(1, 5), NO_UPDATE_FRAME);

	StaticPool lasting(UINT32_MAX);
	lasting.index.Initialize(2);

	EXPECT_FALSE(lasting.Write(3, 5));
}

static void TestDynamicWrites(const PoolIndexType index_type)
{
	PoolIndex pool;
	pool.index_type = index_type;
	pool.expiration_timeout_frames = TIMEOUT_FRAMES;
	pool.Initialize(4);

	const float id = 1.0f;

	pool.GetElementIndex(id, false, true, {5});
	pool.GetElementIndex(id, false, true, {12});

	EXPECT_EQ(pool.GetLastUpdateFrame(id, false, {22}), 12u);
	EXPECT_EQ(pool.GetLastUpdateFrame(id, false, {23}), NO_UPDATE_FRAME);

	pool.GetElementIndex(id, false, true, {23});
	EXPECT_EQ(pool.GetLastUpdateFrame(id, false, {23}), 23u);
}

int main()
{
	TestWriteRenews();
	TestUnwrittenElement();
	TestWriteAfterExpiry();
	TestReads();
	TestWithoutExpiration();
	TestElementOutsidePool();
	TestDynamicWrites(PoolIndexType::RING);
	TestDynamicWrites(PoolIndexType::FIFO);

	return 0;
}
