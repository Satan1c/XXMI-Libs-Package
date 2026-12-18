#include "../../Core/ShaderRegexOutcome.h"

#include <cassert>
#include <vector>

using namespace xxmi::core;

int main()
{
	std::vector<uint32_t> match_ids;
	bool had_error = false;

	record_shader_regex_outcome(&match_ids, &had_error, 0, ShaderRegexOutcome::NoMatch);
	assert(match_ids.empty() && !had_error);

	record_shader_regex_outcome(&match_ids, &had_error, 1, ShaderRegexOutcome::Matched);
	assert(match_ids == std::vector<uint32_t>{ 1 } && !had_error);

	// An errored group is not a match, but taints the whole shader:
	record_shader_regex_outcome(&match_ids, &had_error, 2, ShaderRegexOutcome::Error);
	assert(match_ids == std::vector<uint32_t>{ 1 } && had_error);

	// The error stays recorded when a later group matches:
	record_shader_regex_outcome(&match_ids, &had_error, 3, ShaderRegexOutcome::Matched);
	assert((match_ids == std::vector<uint32_t>{ 1, 3 }) && had_error);

	return 0;
}
