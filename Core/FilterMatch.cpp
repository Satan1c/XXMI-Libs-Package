#include "Core/FilterMatch.h"
#include "Core/Hash.h"

#include <algorithm>

namespace xxmi::core {

namespace {

constexpr unsigned kMaxDistance = 64;

bool matches_hash(const FilterRules &rules, const FilterResource &resource)
{
	if (rules.hashes.empty())
		return true;

	return resource.hash != 0 && std::find(rules.hashes.begin(), rules.hashes.end(), resource.hash) != rules.hashes.end();
}

bool has_dhash_target(const FilterRules &rules)
{
	return !rules.dhashes.empty() || rules.legacy_zero_dhash;
}

// Smallest distance to any target; the legacy target is the zero dhash.
unsigned closest_distance(const FilterRules &rules, const uint64_t resource_dhash)
{
	if (rules.dhashes.empty())
		return HammingDistance(0, resource_dhash);

	unsigned best = kMaxDistance + 1;
	for (const uint64_t target : rules.dhashes)
		best = std::min(best, HammingDistance(target, resource_dhash));

	return best;
}

} // namespace

unsigned MaxDhashDistance(const float confidence)
{
	return static_cast<unsigned>((1.0f - confidence) * static_cast<float>(kMaxDistance));
}

FilterResult EvaluateFilter(const FilterRules &rules, const FilterResource &resource, const DrawCallCounts *draw,
		const FuzzyResolution &resolution, const DhashSource &dhash_source)
{
	FilterResult result;
	result.priority = rules.priority;

	if (rules.never_matches || !matches_hash(rules, resource))
		return result;

	if (!rules.resource.matches(resource.type, resource.desc, resolution))
		return result;

	if (!rules.draw.matches_draw(draw))
		return result;

	result.by_hash = !rules.hashes.empty();

	if (!has_dhash_target(rules)) {
		result.matched = true;
		return result;
	}

	uint64_t resource_dhash = 0;
	if (!dhash_source.get || !dhash_source.get(dhash_source.context, resource_dhash)) {
		result.by_hash = false;
		return result;
	}

	result.has_dhash_distance = true;
	result.dhash_distance = closest_distance(rules, resource_dhash);
	result.matched = result.dhash_distance <= MaxDhashDistance(rules.confidence);
	result.by_hash = result.by_hash && result.matched;
	return result;
}

} // namespace xxmi::core
