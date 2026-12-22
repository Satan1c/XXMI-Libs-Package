#pragma once

#include "Core/FuzzyMatch.h"
#include <cfloat>
#include <cstdint>
#include <vector>
#include <atomic>
#include <memory>

// The draw call options of an override or a filter:
// match_first_vertex, match_first_index, match_first_instance,
// match_vertex_count, match_index_count and match_instance_count.


namespace xxmi::core {

struct DrawCallCounts {
	uint32_t FirstVertex = 0;
	uint32_t FirstIndex = 0;
	uint32_t FirstInstance = 0;
	uint32_t VertexCount = 0;
	uint32_t IndexCount = 0;
	uint32_t InstanceCount = 0;
};

struct DrawCallMatch {
	bool has_draw_context_match = false;
	FuzzyMatch match_first_vertex;
	FuzzyMatch match_first_index;
	FuzzyMatch match_first_instance;
	FuzzyMatch match_vertex_count;
	FuzzyMatch match_index_count;
	FuzzyMatch match_instance_count;

	// Without any draw call option every call matches, even when there is no call to look at.
	// With one, a missing call never matches.
	[[nodiscard]] bool matches_draw(const DrawCallCounts *counts) const
	{
		if (!has_draw_context_match)
			return true;

		if (!counts)
			return false;

		return match_index_count.matches_uint(counts->IndexCount)
			&& match_first_index.matches_uint(counts->FirstIndex)
			&& match_vertex_count.matches_uint(counts->VertexCount)
			&& match_first_vertex.matches_uint(counts->FirstVertex)
			&& match_instance_count.matches_uint(counts->InstanceCount)
			&& match_first_instance.matches_uint(counts->FirstInstance);
	}
};

} // namespace xxmi::core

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

// The match_ options of a Filter section and the one function that tests them:
// the TextureOverride description and draw call options, plus match_hash, match_dhash and match_confidence.
// All options of a filter must match.



namespace xxmi::core {

struct FilterRules {
	FuzzyResourceMatch resource;
	DrawCallMatch draw;

	// match_hash: the texture hash must be one of these.
	std::vector<uint64_t> hashes;

	// match_dhash: the smallest distance to any of these counts.
	std::vector<uint64_t> dhashes;
	float confidence = 0.75f;

	// Filters with no match option, or only match_confidence, compared the dhash against 0.
	// This keeps that behaviour for them.
	bool legacy_zero_dhash = false;

	// Set when an option failed to parse or the description cannot match any resource.
	bool never_matches = false;

	bool has_priority = false;
	int priority = 0;
};

struct FilterResource {
	// The texture hash; 0 for resources that have none.
	uint32_t hash = 0;
	FuzzyResourceType type = FuzzyResourceType::UNKNOWN;
	FuzzyResourceDesc desc;
};

// Computes the resource dhash when the filter needs it, so filters without match_dhash never pay for it.
struct DhashSource {
	bool (*get)(void *context, uint64_t &dhash) = nullptr;
	void *context = nullptr;
};

struct FilterResult {
	bool matched = false;
	bool by_hash = false;
	// Set once a dhash was compared, even when the distance is over the confidence limit.
	bool has_dhash_distance = false;
	// 0 when the filter has no match_dhash.
	unsigned dhash_distance = 0;
	int priority = 0;
};

// Order: hash, description, draw call, then the dhash, which is only computed when the rest passed.
// Draw call options without a draw call never match.
[[nodiscard]] FilterResult EvaluateFilter(const FilterRules &rules, const FilterResource &resource, const DrawCallCounts *draw,
		const FuzzyResolution &resolution, const DhashSource &dhash_source);

// The largest dhash distance a confidence from 0 to 1 accepts, inclusive.
[[nodiscard]] unsigned MaxDhashDistance(float confidence);

} // namespace xxmi::core

namespace xxmi::core {

// A filter can be reassigned from a command list while another thread evaluates it.
// Readers hold an immutable snapshot, so a reassignment never changes or frees the rules under them.
class PublishedFilterRules {
public:
	// The parsed rules stand in until the first Publish; they are copied once, on the first read.
	[[nodiscard]] std::shared_ptr<const FilterRules> Get(const FilterRules &parsed) const
	{
		std::shared_ptr<const FilterRules> expected = current.load();
		if (expected)
			return expected;

		auto seeded = std::make_shared<const FilterRules>(parsed);

		// A Publish that landed first wins over the seed:
		if (current.compare_exchange_strong(expected, seeded))
			return seeded;

		return expected;
	}

	void Publish(std::shared_ptr<const FilterRules> rules) { current.store(std::move(rules)); }

private:
	mutable std::atomic<std::shared_ptr<const FilterRules>> current;
};

}
