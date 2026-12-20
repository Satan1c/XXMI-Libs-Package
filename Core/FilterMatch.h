#pragma once

#include <cfloat>

// The filter_index of a resource's TextureOverride matches,
// found without building the match list.
//
// Match lists are ordered by ascending priority, with fuzzy matches after hash matches.
// So the winner is the first entry that sets a filter_index,
// scanning the fuzzy candidates, then the hash candidates, back to front.
// A fuzzy match therefore wins over any hash match, whatever its priority:
// kept for backwards compatibility.


namespace xxmi::core {

// A TextureOverride that sets no filter_index holds this.
constexpr float kNoFilterIndex = FLT_MAX;

struct FilterIndexLookup {
	float filter_index = kNoFilterIndex;
	bool any_match = false;

	[[nodiscard]] bool Found() const { return filter_index != kNoFilterIndex; }

	// Stops at the first candidate that matches and sets a filter_index.
	// Candidates that match without one still count towards any_match.
	template <typename Candidates, typename MatchesFn, typename FilterIndexFn>
	bool ScanBackwards(Candidates &candidates, const MatchesFn matches, const FilterIndexFn filter_index_of)
	{
		for (auto it = candidates.rbegin(); it != candidates.rend(); ++it) {
			if (!matches(*it))
				continue;

			any_match = true;

			const float candidate_index = filter_index_of(*it);
			if (candidate_index == kNoFilterIndex)
				continue;

			filter_index = candidate_index;
			return true;
		}

		return false;
	}

	// 0.0 when nothing matched, 1.0 when matches set no filter_index.
	[[nodiscard]] float Value() const
	{
		if (!any_match)
			return 0.0f;

		return Found() ? filter_index : 1.0f;
	}
};

// The hash scan is only called when the fuzzy scan finds nothing:
// it is the one that may need the region or resource hash.
template <typename FuzzyScanFn, typename HashScanFn>
FilterIndexLookup FindFilterIndex(const FuzzyScanFn scan_fuzzy, const HashScanFn scan_hash)
{
	FilterIndexLookup lookup;

	if (!scan_fuzzy(lookup))
		scan_hash(lookup);

	return lookup;
}

} // namespace xxmi::core
