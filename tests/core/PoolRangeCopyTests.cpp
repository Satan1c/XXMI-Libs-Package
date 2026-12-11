#include "../../Core/Commands/PoolRangeCopy.h"

#include <cassert>

using namespace xxmi::core;

int main()
{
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
