// What a FILTER pool stores under each of its filters: a resource, a variable or a sound.
#pragma once

#include "Core/FilterMatch.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

namespace xxmi::core {

// One filter used as a key. The address holds for the life of the pool, so commands keep it from load time.
// Values change in place: readers see a new one without an index rebuild.
// An entry that is not stored has no resource, no sound and the default value.
struct FilterPoolEntry {
	FilterPoolEntry(void *filter, const float unset) : filter(filter), variable(unset) {}

	void *const filter;
	uint32_t id = 0;
	std::atomic<void *> resource = nullptr;
	std::atomic<float> variable;
	std::atomic<void *> sound = nullptr;
};

// How the entries get at the filters of the backend. Both run on every match, so they must be cheap.
struct FilterRulesSource {
	FilterRulesPtr (*rules_of)(void *filter) = nullptr;
	uint64_t (*revision)() = nullptr;
};

// The table only says which filters are stored and in what order: its keys and values are entry ids.
// Writers take a mutex; reads and Match take none, except for the index rebuild after a filter rule changed.
class FilterPoolEntries {
public:
	// unset: what a variable read gives when nothing matches or the entry is not stored.
	// reset_on_type_switch: storing one kind drops the others.
	void Configure(const FilterRulesSource &source, float unset, bool reset_on_type_switch);

	// Adds the filter when it is not a key yet, without storing anything. Called while the config loads.
	[[nodiscard]] FilterPoolEntry &EntryOf(void *filter);

	void StoreResource(FilterPoolEntry &entry, void *resource);
	void StoreVariable(FilterPoolEntry &entry, float value);
	void StoreSound(FilterPoolEntry &entry, void *sound);
	void Remove(FilterPoolEntry &entry);
	void Clear();

	[[nodiscard]] size_t Size() const { return table.Size(); }

	// The stored entry that best matches the probe, or nullptr; FilterPoolTable::Match has the order.
	[[nodiscard]] FilterPoolEntry *Match(const FilterPoolProbe &probe);
	// The value to read; entry is nullptr when nothing matched.
	[[nodiscard]] float VariableToRead(const FilterPoolEntry *entry) const
	{
		return entry ? entry->variable.load(std::memory_order_relaxed) : unset_variable;
	}
	// The resource to read: nullptr when nothing matched, and the same when the entry holds only a variable.
	[[nodiscard]] static void *ResourceToRead(const FilterPoolEntry *entry) { return entry ? entry->resource.load() : nullptr; }
	[[nodiscard]] static void *SoundToRead(const FilterPoolEntry *entry) { return entry ? entry->sound.load() : nullptr; }

private:
	class RulesSnapshot;

	void StoreInTable(const FilterPoolEntry &entry);
	void ResetValues(FilterPoolEntry &entry) const;

	FilterRulesSource rules_source;
	float unset_variable = 0.0f;
	bool reset_other_kind = true;

	std::vector<std::unique_ptr<FilterPoolEntry>> entries;
	// The same entries by id, for readers.
	FilterObjectRegistry entry_ids;
	FilterPoolTable table;
	std::mutex writer;
};

} // namespace xxmi::core
