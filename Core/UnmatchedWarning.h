#pragma once

#include <atomic>
#include <climits>

namespace xxmi {

// Decides when to warn that something an ini line looks for is never there.
// A line in a broad section also runs where it cannot match, a depth pass for example,
// so only a line that missed in FRAME_COUNT frames and matched in none is worth a warning.
// Several contexts can record at once.
class UnmatchedWarning {
public:
	static constexpr unsigned FRAME_COUNT = 300;

	// Nothing is left to find out after a match or the warning, so the caller can skip its search.
	[[nodiscard]] bool IsSettled() const { return settled.load(std::memory_order_relaxed); }

	// Returns true once, when the warning is due:
	[[nodiscard]] bool Record(const bool matched, const unsigned frame_no)
	{
		if (matched) {
			settled = true;
			return false;
		}

		if (last_missed_frame.exchange(frame_no) == frame_no)
			return false;

		if (++missed_frames < FRAME_COUNT)
			return false;

		return !settled.exchange(true);
	}

private:
	std::atomic<bool> settled = false;
	std::atomic<unsigned> last_missed_frame = UINT_MAX;
	std::atomic<unsigned> missed_frames = 0;
};

}
