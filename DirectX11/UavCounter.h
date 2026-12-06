#pragma once

// The pUAVInitialCounts entry that leaves a UAV's hidden counter alone,
// and what every resource holds until its ini section sets one.
constexpr unsigned int UAV_COUNT_KEEP = (unsigned int)-1;

// A uav_counter ini value. -1 is the keep sentinel written out,
// so any other negative number is a typo, not a count of four billion.
inline bool ParseUavCounter(int value, unsigned int *counter)
{
	if (value < -1)
		return false;

	*counter = (unsigned int)value;
	return true;
}
