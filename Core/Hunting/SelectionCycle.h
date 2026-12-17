#pragma once

#include <iterator>
#include <set>

namespace xxmi::hunting {

// How a selection step ended, so the caller can pick its log line.
enum class CycleOutcome {
	EMPTY,
	TRAVERSED,
	SEEKED,
	STARTED,
};

// Steps to the item after the selection, wrapping to the first.
// A selection missing from the set starts at the first item.
// With seek_nearest it starts at the first item not below the selection instead:
// buffer hashes age out of the set, so a stale selection should land beside its old place.
// An empty set leaves the selection untouched.
// The caller must hold the hunting lock.
template <typename ItemType>
CycleOutcome SelectNext(const std::set<ItemType> &visited, ItemType &selected, int &selected_pos, const bool seek_nearest)
{
	if (visited.empty())
		return CycleOutcome::EMPTY;

	auto loc = visited.find(selected);
	if (loc != visited.end()) {
		++loc;
		if (loc != visited.end()) {
			++selected_pos;
			selected = *loc;
		} else {
			selected_pos = 0;
			selected = *visited.begin();
		}
		return CycleOutcome::TRAVERSED;
	}

	if (seek_nearest) {
		auto it = visited.lower_bound(selected);
		if (it == visited.end()) {
			it = visited.begin();
			selected_pos = 0;
		} else {
			selected_pos = static_cast<int>(std::distance(visited.begin(), it));
		}
		selected = *it;
		return CycleOutcome::SEEKED;
	}

	selected_pos = 0;
	selected = *visited.begin();
	return CycleOutcome::STARTED;
}

// Steps to the item before the selection, wrapping to the last.
// A selection missing from the set starts at the last item.
// With seek_nearest it starts at the last item below the selection instead.
// An empty set leaves the selection untouched.
// The caller must hold the hunting lock.
template <typename ItemType>
CycleOutcome SelectPrev(const std::set<ItemType> &visited, ItemType &selected, int &selected_pos, const bool seek_nearest)
{
	if (visited.empty())
		return CycleOutcome::EMPTY;

	const int last_pos = static_cast<int>(visited.size()) - 1;

	auto loc = visited.find(selected);
	if (loc != visited.end()) {
		if (loc != visited.begin()) {
			--selected_pos;
			--loc;
			selected = *loc;
		} else {
			selected_pos = last_pos;
			selected = *std::prev(visited.end());
		}
		return CycleOutcome::TRAVERSED;
	}

	if (seek_nearest) {
		auto it = visited.lower_bound(selected);
		if (it == visited.begin()) {
			it = std::prev(visited.end());
			selected_pos = last_pos;
		} else {
			--it;
			selected_pos = static_cast<int>(std::distance(visited.begin(), it));
		}
		selected = *it;
		return CycleOutcome::SEEKED;
	}

	selected_pos = last_pos;
	selected = *std::prev(visited.end());
	return CycleOutcome::STARTED;
}

}
