#pragma once

#include <cstdint>
#include <vector>

namespace xxmi::core {

// Error is a PCRE2 failure (e.g. MATCHLIMIT), not a verdict:
// the shader stays unpatched this session, but the outcome must not be cached as NoMatch.
enum class ShaderRegexOutcome { NoMatch, Matched, Error };

inline void record_shader_regex_outcome(std::vector<uint32_t> *match_ids, bool *had_error,
		uint32_t group_index, ShaderRegexOutcome outcome)
{
	switch (outcome) {
	case ShaderRegexOutcome::Matched:
		match_ids->push_back(group_index);
		break;
	case ShaderRegexOutcome::Error:
		*had_error = true;
		break;
	case ShaderRegexOutcome::NoMatch:
		break;
	}
}

}
