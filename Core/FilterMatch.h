#pragma once

#include "Core/FuzzyMatch.h"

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
