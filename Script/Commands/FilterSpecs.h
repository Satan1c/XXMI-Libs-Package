#pragma once

#include "FilterTargetSpec.h"
#include "ResourceCopySpec.h"

namespace xxmi {

// FilterFoo = null, or FilterFoo = ref FilterBar.
struct FilterCopySpec {
	ParsedFilterTarget dst;
	ParsedFilterTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

// ps-t[FilterFoo] = ref ResourceBar: the destination slot is chosen at run time by the filter.
struct SlotFilterSpec {
	ParsedResourceTarget dst;
	ParsedResourceTarget src;
	ResourceCopyOptions options = ResourceCopyOptions::INVALID;
};

}
