#pragma once

#include "Core/FuzzyMatch.h"
#include <cstdint>
#include <vector>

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
