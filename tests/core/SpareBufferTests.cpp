#include "../../Core/SpareBuffer.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

uint8_t *Alloc(const size_t size) { return static_cast<uint8_t *>(malloc(size)); }

}

int main()
{
	// An empty spare gives nothing:
	{
		SpareBuffer spare;
		EXPECT_TRUE(spare.Take(1) == nullptr);
	}

	// A spare is handed out once, and only for a size it covers:
	{
		SpareBuffer spare;
		uint8_t *buf = Alloc(64);
		spare.Give(buf, 64);

		EXPECT_TRUE(spare.Take(65) == nullptr);
		EXPECT_TRUE(spare.Take(64) == buf);
		EXPECT_TRUE(spare.Take(1) == nullptr);
		free(buf);
	}

	// The larger buffer is the one kept:
	{
		SpareBuffer spare;
		uint8_t *big = Alloc(128);

		spare.Give(big, 128);
		spare.Give(Alloc(32), 32);
		EXPECT_TRUE(spare.Take(128) == big);
		free(big);

		uint8_t *bigger = Alloc(256);

		spare.Give(Alloc(32), 32);
		spare.Give(bigger, 256);
		EXPECT_TRUE(spare.Take(256) == bigger);
		free(bigger);
	}

	// A sole owner's snapshot moves to the spare and is not freed twice:
	{
		SpareBuffer spare;
		uint8_t *buf = Alloc(48);
		std::shared_ptr<uint8_t[]> snapshot(buf, DataCacheDeleter{.capacity = 48});

		spare.Recycle(snapshot);
		snapshot.reset();
		EXPECT_TRUE(spare.Take(48) == buf);
		free(buf);
	}

	// A shared snapshot stays with its readers:
	{
		SpareBuffer spare;
		const std::shared_ptr<uint8_t[]> snapshot(Alloc(48), DataCacheDeleter{.capacity = 48});
		std::shared_ptr<uint8_t[]> reader = snapshot;

		spare.Recycle(snapshot);
		EXPECT_TRUE(spare.Take(1) == nullptr);
	}

	// A buffer that did not come from a DataCacheDeleter is left alone:
	{
		SpareBuffer spare;
		const std::shared_ptr<uint8_t[]> snapshot(new uint8_t[16]);

		spare.Recycle(snapshot);
		EXPECT_TRUE(spare.Take(1) == nullptr);
	}

	return 0;
}
