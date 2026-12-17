#pragma once

#include "ResourceCopySpec.h"

namespace xxmi {

// ps-t[$a:$b] = ref PoolFoo[$c:$d], or the pool range on the left and the slot range on the right.
struct SlotRangeSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// PoolFoo[$a:$b] = ref PoolBar[$c:$d].
struct PoolRangeSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}
