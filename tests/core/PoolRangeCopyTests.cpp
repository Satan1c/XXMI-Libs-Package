#include "Core/Commands/ResourceCommands.h"

#include <cassert>
#include <limits>
#include <string>
#include <utility>
#include <vector>

using namespace xxmi::core;

namespace {

void test_range_bounds_slot_rule()
{
	int first = -1;
	unsigned count = 0;

	// One element, the whole limit, and inclusive ends:
	assert(ResolveRangeBounds(2, 2, 8, false, &first, &count) && first == 2 && count == 1);
	assert(ResolveRangeBounds(0, 7, 8, false, &first, &count) && first == 0 && count == 8);
	assert(ResolveRangeBounds(1.9f, 3.2f, 8, false, &first, &count) && first == 1 && count == 3);

	// start > end, negative and past the limit:
	assert(!ResolveRangeBounds(3, 2, 8, false, &first, &count));
	assert(!ResolveRangeBounds(-1, 2, 8, false, &first, &count));
	assert(!ResolveRangeBounds(0, 8, 8, false, &first, &count));
}

void test_range_bounds_pool_rule()
{
	int first = -1;
	unsigned count = 0;

	// Negative starts wrap in the pool; only the size is bounded:
	assert(ResolveRangeBounds(-2, 1, 4, true, &first, &count) && first == -2 && count == 4);
	assert(ResolveRangeBounds(5, 5, 4, true, &first, &count) && first == 5 && count == 1);
	assert(ResolveRangeBounds(0.9f, 3.5f, 4, true, &first, &count) && count == 4);

	assert(!ResolveRangeBounds(0, 4, 4, true, &first, &count));
	assert(!ResolveRangeBounds(3, 2, 4, true, &first, &count));
	// An empty pool holds no range:
	assert(!ResolveRangeBounds(0, 0, 0, true, &first, &count));
}

// NaN, infinity and values a float cannot count in would be undefined behaviour in the int cast:
void test_range_bounds_reject_unrepresentable_values()
{
	const float nan = std::numeric_limits<float>::quiet_NaN();
	const float inf = std::numeric_limits<float>::infinity();
	int first = 7;
	unsigned count = 9;

	for (const bool wraps : {false, true}) {
		assert(!ResolveRangeBounds(nan, 1, 8, wraps, &first, &count));
		assert(!ResolveRangeBounds(0, nan, 8, wraps, &first, &count));
		assert(!ResolveRangeBounds(0, inf, 8, wraps, &first, &count));
		assert(!ResolveRangeBounds(-inf, 0, 8, wraps, &first, &count));
		assert(!ResolveRangeBounds(0, 3.0e10f, 8, wraps, &first, &count));
		assert(!ResolveRangeBounds(-3.0e10f, 3.0e10f, 0xFFFFFFFFu, wraps, &first, &count));
	}

	assert(first == 7 && count == 9);
}

void test_equal_ranges_order_and_mismatch()
{
	std::vector<std::wstring> trace;
	std::vector<std::pair<unsigned, unsigned>> mismatches;
	int src_first = 0, dst_first = 0;
	unsigned count = 0;

	const auto resolve = [&](const wchar_t *name, const int first, const unsigned size, const bool ok) {
		return [&trace, name, first, size, ok](int *out_first, unsigned *out_size) {
			trace.push_back(name);
			*out_first = first;
			*out_size = size;
			return ok;
		};
	};
	const auto warn = [&](const unsigned dst_count, const unsigned src_count) { mismatches.push_back({dst_count, src_count}); };

	assert(ResolveEqualRanges(resolve(L"src", 1, 3, true), resolve(L"dst", 5, 3, true), warn, &src_first, &dst_first, &count));
	assert(trace == (std::vector<std::wstring>{L"src", L"dst"}));
	assert(src_first == 1 && dst_first == 5 && count == 3 && mismatches.empty());

	// A failed source stops before the destination is resolved:
	trace.clear();
	assert(!ResolveEqualRanges(resolve(L"src", 0, 1, false), resolve(L"dst", 0, 1, true), warn, &src_first, &dst_first, &count));
	assert(trace == (std::vector<std::wstring>{L"src"}));

	trace.clear();
	assert(!ResolveEqualRanges(resolve(L"src", 0, 1, true), resolve(L"dst", 0, 1, false), warn, &src_first, &dst_first, &count));
	assert(trace == (std::vector<std::wstring>{L"src", L"dst"}));
	assert(mismatches.empty());

	// Sizes are compared last and reported as (dst, src):
	assert(!ResolveEqualRanges(resolve(L"src", 0, 2, true), resolve(L"dst", 0, 5, true), warn, &src_first, &dst_first, &count));
	assert(mismatches.size() == 1 && mismatches[0].first == 5 && mismatches[0].second == 2);
}

void test_warning_texts()
{
	assert(PoolRangeSizesDifferText(5, 2, L"Sec] k = v") == L"Pool range sizes differ (5 vs 2)\n - [Sec] k = v]\n");
	assert(PoolRangeWrapsText(L"line") == L"Pool range wraps onto itself, skipping the copy\n - [line]\n");
}

void test_order_in_pool_positions()
{
	const PoolRingPositions ring{4, 1, 0};

	// Different pools never overlap:
	assert(PoolRangeCopyOrderIn(nullptr, 3) == PoolRangeCopyOrder::FORWARD);
	assert(PoolRangeCopyOrderIn(&ring, 3) == PoolRangeCopyOrder::BACKWARD);
	assert(PoolRangeCopyOrderIn(&ring, 1) == PoolRangeCopyOrder::FORWARD);
}

}

int main()
{
	test_range_bounds_slot_rule();
	test_range_bounds_pool_rule();
	test_range_bounds_reject_unrepresentable_values();
	test_equal_ranges_order_and_mismatch();
	test_warning_texts();
	test_order_in_pool_positions();

	// Same position -> NONE:
	assert(PoolRangeCopyOrderFor(4, 1, 1, 2) == PoolRangeCopyOrder::NONE);
	// Dst after src end (distance >= count) -> FORWARD:
	assert(PoolRangeCopyOrderFor(4, 3, 1, 2) == PoolRangeCopyOrder::FORWARD);
	assert(PoolRangeCopyOrderFor(4, 0, 2, 2) == PoolRangeCopyOrder::FORWARD);
	// Dst inside src, no overlap from the other side (0 < distance < count,
	// size - distance >= count) -> BACKWARD:
	assert(PoolRangeCopyOrderFor(4, 1, 0, 3) == PoolRangeCopyOrder::BACKWARD);
	// Wrap onto itself -> INVALID (distance in (0, count) but size - distance < count):
	assert(PoolRangeCopyOrderFor(4, 2, 0, 3) == PoolRangeCopyOrder::INVALID);
	assert(PoolRangeCopyOrderFor(4, 1, 3, 3) == PoolRangeCopyOrder::INVALID);
}
