#pragma once

#include <cstdint>

namespace xxmi {

// The pUAVInitialCounts entry that leaves a UAV's hidden counter alone,
// and what every resource holds until its ini section sets one.
constexpr uint32_t UAV_COUNT_KEEP = UINT32_MAX;

// A uav_counter ini value. -1 is the keep sentinel written out,
// so any other negative number is a typo, not a count of four billion.
inline bool ParseUavCounter(const int value, uint32_t *counter)
{
	if (value < -1)
		return false;

	*counter = static_cast<uint32_t>(value);
	return true;
}

} // namespace xxmi
