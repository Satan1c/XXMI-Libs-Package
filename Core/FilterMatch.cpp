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

namespace xxmi::core {

namespace {

// One dhash read per Match call, however many entries ask for it.
struct DhashOnce {
	DhashSource source;
	bool done = false;
	bool ok = false;
	uint64_t value = 0;
};

bool read_dhash_once(void *context, uint64_t &dhash)
{
	DhashOnce *once = static_cast<DhashOnce *>(context);

	if (!once->done) {
		once->done = true;
		once->ok = once->source.get && once->source.get(once->source.context, once->value);
	}

	dhash = once->value;
	return once->ok;
}

struct Candidate {
	bool found = false;
	uint32_t position = 0;
	FilterResult result;
};

unsigned distance_of(const FilterResult &result)
{
	return result.has_dhash_distance ? result.dhash_distance : 0;
}

bool is_better(const FilterResult &result, const uint32_t position, const Candidate &best)
{
	if (!best.found)
		return true;

	if (result.priority != best.result.priority)
		return result.priority > best.result.priority;

	if (result.by_hash != best.result.by_hash)
		return result.by_hash;

	if (distance_of(result) != distance_of(best.result))
		return distance_of(result) < distance_of(best.result);

	return position < best.position;
}

// A candidate that cannot beat the best so far is not worth evaluating, which skips its dhash too.
bool cannot_win(const FilterRules &rules, const Candidate &best)
{
	if (!best.found)
		return false;

	if (rules.priority != best.result.priority)
		return rules.priority < best.result.priority;

	return best.result.by_hash && rules.hashes.empty();
}

constexpr unsigned HASH_SHIFT = 32;

} // namespace

FilterObjectRegistry::FilterObjectRegistry()
	: objects(std::make_shared<const std::vector<void *>>())
{}

uint32_t FilterObjectRegistry::IdOf(void *object)
{
	const std::lock_guard<std::mutex> lock(writer);

	const std::shared_ptr<const std::vector<void *>> current = objects.load();
	const auto found = std::find(current->begin(), current->end(), object);
	if (found != current->end())
		return static_cast<uint32_t>(found - current->begin());

	auto next = std::make_shared<std::vector<void *>>(*current);
	next->push_back(object);
	objects.store(std::move(next));

	return static_cast<uint32_t>(current->size());
}

FilterPoolTable::FilterPoolTable()
	: state(std::make_shared<const State>())
{}

void FilterPoolTable::Store(const FilterPoolRules &rules, const uint64_t revision, const uint32_t key, const uint32_t value)
{
	const std::lock_guard<std::mutex> lock(writer);

	State next = *state.load();
	const auto found = std::find_if(next.entries.begin(), next.entries.end(), [key](const Entry &entry) { return entry.key == key; });
	if (found != next.entries.end())
		found->value = value;
	else
		next.entries.push_back({ key, value });

	Publish(std::move(next), rules, revision);
}

bool FilterPoolTable::Remove(const FilterPoolRules &rules, const uint64_t revision, const uint32_t key)
{
	const std::lock_guard<std::mutex> lock(writer);

	State next = *state.load();
	const auto found = std::find_if(next.entries.begin(), next.entries.end(), [key](const Entry &entry) { return entry.key == key; });
	if (found == next.entries.end())
		return false;

	next.entries.erase(found);
	Publish(std::move(next), rules, revision);
	return true;
}

void FilterPoolTable::Clear()
{
	const std::lock_guard<std::mutex> lock(writer);
	state.store(std::make_shared<const State>());
}

void FilterPoolTable::Refresh(const FilterPoolRules &rules, const uint64_t revision)
{
	if (state.load()->indexed_revision == revision)
		return;

	const std::lock_guard<std::mutex> lock(writer);

	State next = *state.load();
	if (next.indexed_revision == revision)
		return;

	Publish(std::move(next), rules, revision);
}

bool FilterPoolTable::Find(const uint32_t key, uint32_t &value) const
{
	const std::shared_ptr<const State> current = state.load();

	for (const Entry &entry : current->entries) {
		if (entry.key == key) {
			value = entry.value;
			return true;
		}
	}

	return false;
}

void FilterPoolTable::BuildIndex(State &next, const FilterPoolRules &rules, const uint64_t revision)
{
	next.by_hash.clear();
	next.unhashed.clear();

	for (uint32_t position = 0; position < next.entries.size(); position++) {
		const FilterRulesPtr entry_rules = rules.get(rules.context, next.entries[position].key);
		if (!entry_rules)
			continue;

		if (entry_rules->hashes.empty()) {
			next.unhashed.push_back(position);
			continue;
		}

		// A hash over 32 bits never matches a texture hash, so it needs no bucket.
		for (const uint64_t hash : entry_rules->hashes) {
			if (hash > UINT32_MAX)
				continue;

			next.by_hash.push_back((hash << HASH_SHIFT) | position);
		}
	}

	std::sort(next.by_hash.begin(), next.by_hash.end());
	next.by_hash.erase(std::unique(next.by_hash.begin(), next.by_hash.end()), next.by_hash.end());

	next.indexed_revision = revision;
}

void FilterPoolTable::Publish(State next, const FilterPoolRules &rules, const uint64_t revision)
{
	BuildIndex(next, rules, revision);
	state.store(std::make_shared<const State>(std::move(next)));
}

bool FilterPoolTable::Match(const FilterPoolRules &rules, const uint64_t revision, const FilterPoolProbe &probe, uint32_t &value) const
{
	const std::shared_ptr<const State> current = state.load();
	if (!probe.has_resource || current->entries.empty())
		return false;

	DhashOnce once{ probe.dhash };
	const DhashSource shared{ read_dhash_once, &once };
	Candidate best;

	const auto consider = [&](const uint32_t position) {
		const FilterRulesPtr entry_rules = rules.get(rules.context, current->entries[position].key);
		if (!entry_rules || cannot_win(*entry_rules, best))
			return;

		const FilterResult result = EvaluateFilter(*entry_rules, probe.resource, probe.draw, probe.resolution, shared);
		if (result.matched && is_better(result, position, best))
			best = { true, position, result };
	};

	if (current->indexed_revision != revision) {
		for (uint32_t position = 0; position < current->entries.size(); position++)
			consider(position);
	} else {
		if (probe.resource.hash != 0) {
			const uint64_t hash = probe.resource.hash;
			for (auto it = std::lower_bound(current->by_hash.begin(), current->by_hash.end(), hash << HASH_SHIFT);
					it != current->by_hash.end() && (*it >> HASH_SHIFT) == hash; ++it)
				consider(static_cast<uint32_t>(*it));
		}

		for (const uint32_t position : current->unhashed)
			consider(position);
	}

	if (!best.found)
		return false;

	value = current->entries[best.position].value;
	return true;
}

} // namespace xxmi::core
