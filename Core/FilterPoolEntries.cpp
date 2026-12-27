#include "Core/FilterPoolEntries.h"

#include <algorithm>

namespace xxmi::core {

// Keeps the entry list alive while the table looks filters up by id.
class FilterPoolEntries::RulesSnapshot {
public:
	explicit RulesSnapshot(const FilterPoolEntries &pool)
		: listed(pool.entry_ids.Snapshot()), rules_of(pool.rules_source.rules_of)
	{}

	[[nodiscard]] FilterPoolRules Rules() const { return { RulesOfEntry, this }; }

	// nullptr for an entry added after the snapshot.
	[[nodiscard]] FilterPoolEntry *Entry(const uint32_t id) const
	{
		return id < listed->size() ? static_cast<FilterPoolEntry *>((*listed)[id]) : nullptr;
	}

private:
	static FilterRulesPtr RulesOfEntry(const void *context, const uint32_t id)
	{
		const RulesSnapshot *snapshot = static_cast<const RulesSnapshot *>(context);
		const FilterPoolEntry *entry = snapshot->Entry(id);

		return entry ? snapshot->rules_of(entry->filter) : nullptr;
	}

	std::shared_ptr<const std::vector<void *>> listed;
	FilterRulesPtr (*rules_of)(void *filter);
};

void FilterPoolEntries::Configure(const FilterRulesSource &source, const float unset, const bool reset_on_type_switch)
{
	rules_source = source;
	unset_variable = unset;
	reset_other_kind = reset_on_type_switch;
}

FilterPoolEntry &FilterPoolEntries::EntryOf(void *filter)
{
	const std::lock_guard<std::mutex> lock(writer);

	const auto found = std::find_if(entries.begin(), entries.end(),
			[filter](const std::unique_ptr<FilterPoolEntry> &entry) { return entry->filter == filter; });
	if (found != entries.end())
		return **found;

	FilterPoolEntry &added = *entries.emplace_back(std::make_unique<FilterPoolEntry>(filter, unset_variable));
	added.id = entry_ids.IdOf(&added);

	return added;
}

void FilterPoolEntries::StoreResource(FilterPoolEntry &entry, void *resource)
{
	const std::lock_guard<std::mutex> lock(writer);

	if (reset_other_kind) {
		entry.variable.store(unset_variable, std::memory_order_relaxed);
		entry.sound = nullptr;
	}

	entry.resource = resource;
	StoreInTable(entry);
}

// The value goes in before the table lists the entry, so a match never finds a first store without it.
void FilterPoolEntries::StoreVariable(FilterPoolEntry &entry, const float value)
{
	const std::lock_guard<std::mutex> lock(writer);

	if (reset_other_kind) {
		entry.resource = nullptr;
		entry.sound = nullptr;
	}

	entry.variable.store(value, std::memory_order_relaxed);
	StoreInTable(entry);
}

void FilterPoolEntries::StoreSound(FilterPoolEntry &entry, void *sound)
{
	const std::lock_guard<std::mutex> lock(writer);

	if (reset_other_kind) {
		entry.resource = nullptr;
		entry.variable.store(unset_variable, std::memory_order_relaxed);
	}

	entry.sound = sound;
	StoreInTable(entry);
}

void FilterPoolEntries::Remove(FilterPoolEntry &entry)
{
	const std::lock_guard<std::mutex> lock(writer);

	const RulesSnapshot snapshot(*this);
	table.Remove(snapshot.Rules(), rules_source.revision(), entry.id);

	ResetValues(entry);
}

void FilterPoolEntries::Clear()
{
	const std::lock_guard<std::mutex> lock(writer);

	table.Clear();

	for (const std::unique_ptr<FilterPoolEntry> &entry : entries)
		ResetValues(*entry);
}

FilterPoolEntry *FilterPoolEntries::Match(const FilterPoolProbe &probe)
{
	const RulesSnapshot snapshot(*this);
	const uint64_t revision = rules_source.revision();
	uint32_t id;

	table.Refresh(snapshot.Rules(), revision);

	if (!table.Match(snapshot.Rules(), revision, probe, id))
		return nullptr;

	return snapshot.Entry(id);
}

// An entry that is already stored keeps its position, and its index stays valid.
void FilterPoolEntries::StoreInTable(const FilterPoolEntry &entry)
{
	uint32_t stored;
	if (table.Find(entry.id, stored))
		return;

	const RulesSnapshot snapshot(*this);
	table.Store(snapshot.Rules(), rules_source.revision(), entry.id, entry.id);
}

void FilterPoolEntries::ResetValues(FilterPoolEntry &entry) const
{
	entry.resource = nullptr;
	entry.variable.store(unset_variable, std::memory_order_relaxed);
	entry.sound = nullptr;
}

} // namespace xxmi::core
