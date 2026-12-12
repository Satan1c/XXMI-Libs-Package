#pragma once

#include <cstdint>

namespace xxmi {

// The pUAVInitialCounts entry that leaves a UAV's hidden counter alone,
// and what every resource holds until its ini section sets one.
constexpr uint32_t UAV_COUNT_KEEP = UINT32_MAX;

} // namespace xxmi
