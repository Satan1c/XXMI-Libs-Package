#include "../../Core/CacheReadTypes.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

constexpr DataCacheBindFlags kVertexAndIndex = static_cast<DataCacheBindFlags>(
	static_cast<int>(DataCacheBindFlags::VERTEX_BUFFER) | static_cast<int>(DataCacheBindFlags::INDEX_BUFFER));

}

int main()
{
	// Without region hashing the user's list is all there is:
	{
		CacheReadTypes read;
		read.Note(DataCacheBindFlags::CONSTANT_BUFFER);

		EXPECT_TRUE(EffectiveCacheTypes(DataCacheBindFlags::INVALID, false, read.Types()) == DataCacheBindFlags::INVALID);
		EXPECT_TRUE(EffectiveCacheTypes(DataCacheBindFlags::SHADER_RESOURCE, false, read.Types()) == DataCacheBindFlags::SHADER_RESOURCE);
	}

	// Vertex and index buffers are always read, whatever the INIs hash:
	{
		const CacheReadTypes read;
		EXPECT_TRUE(read.Types() == kVertexAndIndex);
		EXPECT_TRUE(EffectiveCacheTypes(DataCacheBindFlags::INVALID, true, read.Types()) == kVertexAndIndex);
	}

	// The noted types, the new buffer kinds included, add to the user's list:
	{
		CacheReadTypes read;
		read.Note(DataCacheBindFlags::SHADER_RESOURCE);
		read.Note(DataCacheBindFlags::UNORDERED_ACCESS);

		const DataCacheBindFlags merged = EffectiveCacheTypes(DataCacheBindFlags::CONSTANT_BUFFER, true, read.Types());
		constexpr DataCacheBindFlags expected = DataCacheBindFlags::ALL_MASK;

		EXPECT_TRUE(merged == expected);
	}

	// A narrower note leaves the types it does not name out:
	{
		CacheReadTypes read;
		read.Note(DataCacheBindFlags::CONSTANT_BUFFER);

		EXPECT_FALSE(read.Types() & DataCacheBindFlags::SHADER_RESOURCE);
		EXPECT_FALSE(read.Types() & DataCacheBindFlags::UNORDERED_ACCESS);
	}

	// Clearing forgets what was noted:
	{
		CacheReadTypes read;
		read.Note(DataCacheBindFlags::ALL_MASK);
		read.Clear();

		EXPECT_TRUE(read.Types() == kVertexAndIndex);
	}

	// Only a new bit counts as widening:
	{
		EXPECT_FALSE(CacheTypesWidened(DataCacheBindFlags::ALL_MASK, DataCacheBindFlags::ALL_MASK));
		EXPECT_FALSE(CacheTypesWidened(DataCacheBindFlags::ALL_MASK, DataCacheBindFlags::CONSTANT_BUFFER));
		EXPECT_FALSE(CacheTypesWidened(DataCacheBindFlags::CONSTANT_BUFFER, DataCacheBindFlags::INVALID));
		EXPECT_TRUE(CacheTypesWidened(DataCacheBindFlags::INVALID, DataCacheBindFlags::CONSTANT_BUFFER));
		EXPECT_TRUE(CacheTypesWidened(DataCacheBindFlags::CONSTANT_BUFFER, kVertexAndIndex));
	}

	return 0;
}
