#include "../../Core/BlobStoreFormat.h"

#include <cassert>
#include <cstdint>

using namespace xxmi::core;

static void test_range_valid()
{
	assert(blob_store_range_valid(100, 50, 1000));
	assert(blob_store_range_valid(0, 1000, 1000));
	assert(blob_store_range_valid(1000, 0, 1000));
	assert(blob_store_range_valid(0, 0, 0));

	assert(!blob_store_range_valid(1001, 0, 1000));
	assert(!blob_store_range_valid(990, 11, 1000));
	assert(!blob_store_range_valid(0, 1001, 1000));
}

static void test_range_valid_overflow()
{
	// offset + size wraps around to a small value that a naive sum check would accept:
	assert(!blob_store_range_valid(UINT64_MAX - 1, 4, 1000));
	assert(!blob_store_range_valid(8, UINT64_MAX, 1000));
	assert(!blob_store_range_valid(UINT64_MAX, 2, UINT64_MAX));
	assert(blob_store_range_valid(UINT64_MAX - 4, 4, UINT64_MAX));
}

static void test_block_valid()
{
	constexpr uint64_t a = BLOB_STORE_BLOCK_ALIGNMENT;

	assert(blob_store_block_valid(0, 100, 2 * a));
	assert(blob_store_block_valid(a, a, 2 * a));
	assert(!blob_store_block_valid(a, a + 1, 2 * a));
	assert(!blob_store_block_valid(2 * a, 1, 2 * a));

	assert(!blob_store_block_valid(a + 1, 10, 4 * a));
	assert(!blob_store_block_valid(a - 1, 1, 4 * a));
}

static void test_block_valid_zero_size()
{
	constexpr uint64_t a = BLOB_STORE_BLOCK_ALIGNMENT;

	// A zero-size record is tolerated whatever its offset, so it is not checked for alignment or range:
	assert(blob_store_block_valid(0, 0, 0));
	assert(blob_store_block_valid(a + 1, 0, a));
	assert(blob_store_block_valid(10 * a, 0, a));
}

int main()
{
	test_range_valid();
	test_range_valid_overflow();
	test_block_valid();
	test_block_valid_zero_size();
	return 0;
}
