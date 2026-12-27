// What a FILTER pool stores under its filters: writes, reads, defaults, order and entries that change kind.
#include "Core/Commands/ResourceCommands.h"
#include "Core/FilterPoolEntries.h"
#include "tests/test_support.h"

#include <atomic>
#include <functional>
#include <memory>
#include <thread>
#include <utility>

using namespace xxmi;
using namespace xxmi::core;

namespace {

constexpr float DEFAULT_VALUE = -1.0f;
constexpr uint64_t RESOURCE_DHASH = 0xFF00;

uint64_t revision = 1;
std::atomic<int> rule_reads = 0;
// Runs when the rules of a filter are read: for a first store, just before the table lists the entry.
std::function<void()> on_rules_read;

struct FakeFilter {
	FilterRules rules;
};

FilterRulesPtr RulesOf(void *filter)
{
	rule_reads++;
	if (on_rules_read)
		on_rules_read();

	return std::make_shared<const FilterRules>(static_cast<FakeFilter *>(filter)->rules);
}

uint64_t Revision()
{
	return revision;
}

FakeFilter HashFilter(const uint64_t hash, const int priority = 0)
{
	FakeFilter filter;
	filter.rules.hashes = { hash };
	filter.rules.priority = priority;
	return filter;
}

FakeFilter DhashFilter(const uint64_t dhash)
{
	FakeFilter filter;
	filter.rules.dhashes = { dhash };
	return filter;
}

struct Pool {
	FilterPoolEntries entries;

	explicit Pool(const bool reset_on_type_switch = true)
	{
		entries.Configure({ RulesOf, Revision }, DEFAULT_VALUE, reset_on_type_switch);
	}

	void Write(FakeFilter &filter, const float value) { entries.StoreVariable(entries.EntryOf(&filter), value); }
	void WriteResource(FakeFilter &filter, int &resource) { entries.StoreResource(entries.EntryOf(&filter), &resource); }
	void WriteSound(FakeFilter &filter, int &sound) { entries.StoreSound(entries.EntryOf(&filter), &sound); }
	void Remove(FakeFilter &filter) { entries.Remove(entries.EntryOf(&filter)); }

	float Read(FakeFilter &filter) { return entries.VariableToRead(&entries.EntryOf(&filter)); }
	void *Resource(FakeFilter &filter) { return entries.EntryOf(&filter).resource; }

	FilterPoolEntry *Match(const uint32_t hash)
	{
		FilterPoolProbe probe;
		probe.has_resource = true;
		probe.resource.hash = hash;
		probe.resource.type = FuzzyResourceType::TEXTURE2D;
		probe.dhash.get = [](void *, uint64_t &dhash) {
			dhash = RESOURCE_DHASH;
			return true;
		};

		return entries.Match(probe);
	}

	float MatchVariable(const uint32_t hash) { return entries.VariableToRead(Match(hash)); }
	void *MatchResource(const uint32_t hash) { return FilterPoolEntries::ResourceToRead(Match(hash)); }
	void *MatchSound(const uint32_t hash) { return FilterPoolEntries::SoundToRead(Match(hash)); }
};

class SilentContext : public ExecutionContext {
public:
	void ScriptLog(const wchar_t *) override {}
};

class ReadExpression : public Expression {
public:
	explicit ReadExpression(std::function<float()> read) : read(std::move(read)) {}
	float evaluate(ExecutionContext &) override { return read(); }

private:
	std::function<float()> read;
};

// Runs `$Pool[filter] = right_side` the way the backend wires it.
void Assign(Pool &pool, FakeFilter &filter, std::function<float()> right_side)
{
	SilentContext context;
	PoolVariableOperation operation;

	operation.expression = std::make_unique<ReadExpression>(std::move(right_side));
	operation.target_kind = PoolVariableOperation::TargetKind::FILTER_ENTRY;
	operation.store_entry = [&](const float value) { pool.Write(filter, value); };
	operation.analyse_frame = [] { return false; };
	operation.run(context);
}

}

static void TestWriteAndOverwrite()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);

	pool.Write(filter, 40);
	EXPECT_EQ(pool.Read(filter), 40.0f);
	EXPECT_EQ(pool.MatchVariable(0x11), 40.0f);

	pool.Write(filter, 41);
	EXPECT_EQ(pool.Read(filter), 41.0f);
	EXPECT_EQ(pool.MatchVariable(0x11), 41.0f);
	EXPECT_EQ(pool.entries.Size(), 1u);
}

static void TestDefaultWhenUnsetOrUnmatched()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);

	EXPECT_EQ(pool.Read(filter), DEFAULT_VALUE);
	EXPECT_EQ(pool.MatchVariable(0x11), DEFAULT_VALUE);

	pool.Write(filter, 40);
	EXPECT_EQ(pool.MatchVariable(0x22), DEFAULT_VALUE);
	EXPECT_EQ(pool.MatchVariable(0), DEFAULT_VALUE);
}

static void TestReadsCreateNoEntry()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);

	pool.Read(filter);
	pool.MatchVariable(0x11);

	EXPECT_EQ(pool.entries.Size(), 0u);
	EXPECT_TRUE(pool.Match(0x11) == nullptr);
}

static void TestWriteToAStoredEntryKeepsTheIndex()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	pool.Write(filter, 40);
	rule_reads = 0;

	pool.Write(filter, 41);
	pool.WriteResource(filter, resource);
	EXPECT_EQ(rule_reads.load(), 0);
	EXPECT_TRUE(pool.Match(0x11)->resource == &resource);
}

static void TestOverwriteKeepsTheOrder()
{
	Pool pool;
	FakeFilter first = HashFilter(0x11);
	FakeFilter second = HashFilter(0x11);

	pool.Write(first, 1);
	pool.Write(second, 2);
	pool.Write(first, 3);
	EXPECT_EQ(pool.MatchVariable(0x11), 3.0f);

	pool.Remove(first);
	pool.Write(first, 4);
	EXPECT_EQ(pool.MatchVariable(0x11), 2.0f);
}

static void TestWinnerOrder()
{
	Pool pool;
	FakeFilter far = DhashFilter(RESOURCE_DHASH ^ 0x3F);
	FakeFilter near = DhashFilter(RESOURCE_DHASH ^ 0x01);
	FakeFilter exact = HashFilter(0x11);
	FakeFilter preferred = HashFilter(0x11, 5);

	pool.Write(far, 1);
	pool.Write(near, 2);
	EXPECT_EQ(pool.MatchVariable(0x11), 2.0f);

	pool.Write(exact, 3);
	EXPECT_EQ(pool.MatchVariable(0x11), 3.0f);

	pool.Write(preferred, 4);
	EXPECT_EQ(pool.MatchVariable(0x11), 4.0f);
}

static void TestStoringOneKindDropsTheOther()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	pool.Write(filter, 40);
	pool.WriteResource(filter, resource);
	EXPECT_EQ(pool.Read(filter), DEFAULT_VALUE);
	EXPECT_TRUE(pool.Resource(filter) == &resource);

	pool.Write(filter, 41);
	EXPECT_EQ(pool.Read(filter), 41.0f);
	EXPECT_TRUE(pool.Resource(filter) == nullptr);
	EXPECT_EQ(pool.entries.Size(), 1u);
}

static void TestBothKindsStayWithoutTheReset()
{
	Pool pool(false);
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	pool.Write(filter, 40);
	pool.WriteResource(filter, resource);
	EXPECT_EQ(pool.Read(filter), 40.0f);

	pool.Write(filter, 41);
	EXPECT_TRUE(pool.Resource(filter) == &resource);
}

static void TestStoringASoundDropsTheOthers()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;
	int sound = 0;

	pool.WriteResource(filter, resource);
	pool.WriteSound(filter, sound);
	EXPECT_TRUE(pool.MatchSound(0x11) == &sound);
	EXPECT_TRUE(pool.MatchResource(0x11) == nullptr);

	pool.Write(filter, 40);
	EXPECT_TRUE(pool.MatchSound(0x11) == nullptr);

	pool.WriteSound(filter, sound);
	EXPECT_EQ(pool.MatchVariable(0x11), DEFAULT_VALUE);

	pool.WriteResource(filter, resource);
	EXPECT_TRUE(pool.MatchSound(0x11) == nullptr);
	EXPECT_EQ(pool.entries.Size(), 1u);
}

static void TestASoundStaysWithoutTheReset()
{
	Pool pool(false);
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;
	int sound = 0;

	pool.WriteSound(filter, sound);
	pool.WriteResource(filter, resource);
	pool.Write(filter, 40);
	EXPECT_TRUE(pool.MatchSound(0x11) == &sound);
	EXPECT_TRUE(pool.MatchResource(0x11) == &resource);
	EXPECT_EQ(pool.MatchVariable(0x11), 40.0f);

	pool.Remove(filter);
	pool.Write(filter, 41);
	EXPECT_TRUE(pool.MatchSound(0x11) == nullptr);
}

static void TestSoundReadNeedsAMatch()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	int sound = 0;

	pool.WriteSound(filter, sound);
	EXPECT_TRUE(pool.MatchSound(0x22) == nullptr);
	EXPECT_TRUE(pool.MatchSound(0x11) == &sound);
}

// The winner comes from all entries, so a resource can hide a variable that also matches.
static void TestWinnerOfTheOtherKind()
{
	Pool pool;
	FakeFilter with_variable = HashFilter(0x11);
	FakeFilter with_resource = HashFilter(0x11, 5);
	int resource = 0;

	pool.Write(with_variable, 40);
	pool.WriteResource(with_resource, resource);

	EXPECT_EQ(pool.MatchVariable(0x11), DEFAULT_VALUE);
	EXPECT_TRUE(pool.Match(0x11)->resource == &resource);
}

static void TestResourceReadNeedsAResource()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	EXPECT_TRUE(pool.MatchResource(0x11) == nullptr);

	pool.WriteResource(filter, resource);
	EXPECT_TRUE(pool.MatchResource(0x11) == &resource);

	pool.Write(filter, 40);
	EXPECT_TRUE(pool.Match(0x11) != nullptr);
	EXPECT_TRUE(pool.MatchResource(0x11) == nullptr);
}

// The variable wins and has no resource, so the resource of the other entry is not read in its place.
static void TestVariableHidesAResource()
{
	Pool pool;
	FakeFilter with_resource = HashFilter(0x11);
	FakeFilter with_variable = HashFilter(0x11, 5);
	int resource = 0;

	pool.WriteResource(with_resource, resource);
	pool.Write(with_variable, 40);

	EXPECT_TRUE(pool.MatchResource(0x11) == nullptr);
}

// A match on another thread can find the entry as soon as it is listed.
static void TestFirstStoreListsTheEntryWithItsValue()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	const FilterPoolEntry &entry = pool.entries.EntryOf(&filter);
	float listed_value = 0.0f;

	on_rules_read = [&] { listed_value = pool.entries.VariableToRead(&entry); };
	pool.Write(filter, 40);
	on_rules_read = nullptr;

	EXPECT_EQ(listed_value, 40.0f);
}

static void TestFirstStoreDoesNotMatchItself()
{
	Pool pool;
	FakeFilter stored = HashFilter(0x11);
	FakeFilter preferred = HashFilter(0x11, 5);

	pool.Write(stored, 40);
	Assign(pool, preferred, [&] { return pool.MatchVariable(0x11); });

	EXPECT_EQ(pool.Read(preferred), 40.0f);
	EXPECT_EQ(pool.entries.Size(), 2u);
}

static void TestFirstStoreReadsItsOwnDefault()
{
	Pool pool;
	FakeFilter stored = HashFilter(0x11);
	FakeFilter preferred = HashFilter(0x11, 5);

	pool.Write(stored, 40);
	Assign(pool, preferred, [&] { return pool.Read(preferred) + pool.MatchVariable(0x11); });

	EXPECT_EQ(pool.Read(preferred), DEFAULT_VALUE + 40.0f);
}

// The default comes back with the removal, so a later store of the other kind cannot bring the old value out.
static void TestResourceStoreAfterRemove(const bool reset_on_type_switch)
{
	Pool pool(reset_on_type_switch);
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	pool.Write(filter, 40);
	pool.Remove(filter);
	EXPECT_EQ(pool.Read(filter), DEFAULT_VALUE);

	pool.WriteResource(filter, resource);
	EXPECT_EQ(pool.MatchVariable(0x11), DEFAULT_VALUE);
	EXPECT_TRUE(pool.MatchResource(0x11) == &resource);
}

static void TestWriteAfterRemove(const bool reset_on_type_switch)
{
	Pool pool(reset_on_type_switch);
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	pool.WriteResource(filter, resource);
	pool.Remove(filter);
	pool.Write(filter, 40);

	EXPECT_EQ(pool.MatchVariable(0x11), 40.0f);
	EXPECT_TRUE(pool.MatchResource(0x11) == nullptr);
	EXPECT_EQ(pool.entries.Size(), 1u);
}

// The right side changes the entry the line stores to, so the kind switch must come after it.
static void TestRightSideChangesItsOwnEntry(const bool reset_on_type_switch)
{
	Pool pool(reset_on_type_switch);
	FakeFilter filter = HashFilter(0x11);
	int resource = 0;

	Assign(pool, filter, [&] {
		pool.WriteResource(filter, resource);
		return 40.0f;
	});
	EXPECT_EQ(pool.MatchVariable(0x11), 40.0f);
	EXPECT_TRUE(pool.MatchResource(0x11) == (reset_on_type_switch ? nullptr : &resource));

	Assign(pool, filter, [&] {
		pool.Remove(filter);
		return 41.0f;
	});
	EXPECT_EQ(pool.MatchVariable(0x11), 41.0f);
	EXPECT_EQ(pool.entries.Size(), 1u);
}

static void TestRemoveAndClear()
{
	Pool pool(false);
	FakeFilter first = HashFilter(0x11);
	FakeFilter second = HashFilter(0x22);
	int resource = 0;

	pool.Write(first, 40);
	pool.WriteResource(first, resource);
	pool.Write(second, 41);

	pool.Remove(first);
	EXPECT_EQ(pool.entries.Size(), 1u);
	EXPECT_EQ(pool.Read(first), DEFAULT_VALUE);
	EXPECT_TRUE(pool.Resource(first) == nullptr);

	pool.Remove(first);
	EXPECT_EQ(pool.entries.Size(), 1u);

	PoolIndex index;
	reset_pool_keys(index, pool.entries);
	EXPECT_EQ(pool.entries.Size(), 0u);
	EXPECT_EQ(pool.Read(second), DEFAULT_VALUE);
	EXPECT_EQ(pool.MatchVariable(0x22), DEFAULT_VALUE);
}

static void TestRuleChangeMovesTheMatch()
{
	Pool pool;
	FakeFilter filter = HashFilter(0x11);
	pool.Write(filter, 40);

	filter.rules.hashes = { 0x22 };
	revision++;

	EXPECT_EQ(pool.MatchVariable(0x11), DEFAULT_VALUE);
	EXPECT_EQ(pool.MatchVariable(0x22), 40.0f);
}

// Entries come and go beside readers; a match must give the stored resource, or none.
static void TestMatchBesideWriters()
{
	Pool pool;
	FakeFilter kept = HashFilter(0x11);
	FakeFilter changing = HashFilter(0x22);
	int resource = 0;
	pool.WriteResource(kept, resource);

	std::atomic<bool> stop = false;
	std::atomic<int> bad = 0;
	std::thread reader([&] {
		while (!stop) {
			const FilterPoolEntry *entry = pool.Match(0x11);
			if (!entry || entry->resource != &resource)
				bad++;

			entry = pool.Match(0x22);
			if (entry && entry->filter != &changing)
				bad++;
		}
	});

	for (int round = 0; round < 2000; round++) {
		pool.WriteResource(changing, resource);
		pool.Remove(changing);
	}

	stop = true;
	reader.join();
	EXPECT_EQ(bad.load(), 0);
}

int main()
{
	TestWriteAndOverwrite();
	TestDefaultWhenUnsetOrUnmatched();
	TestReadsCreateNoEntry();
	TestWriteToAStoredEntryKeepsTheIndex();
	TestOverwriteKeepsTheOrder();
	TestWinnerOrder();
	TestStoringOneKindDropsTheOther();
	TestBothKindsStayWithoutTheReset();
	TestStoringASoundDropsTheOthers();
	TestASoundStaysWithoutTheReset();
	TestSoundReadNeedsAMatch();
	TestWinnerOfTheOtherKind();
	TestResourceReadNeedsAResource();
	TestVariableHidesAResource();
	TestFirstStoreListsTheEntryWithItsValue();
	TestFirstStoreDoesNotMatchItself();
	TestFirstStoreReadsItsOwnDefault();
	for (const bool reset_on_type_switch : { true, false }) {
		TestResourceStoreAfterRemove(reset_on_type_switch);
		TestWriteAfterRemove(reset_on_type_switch);
		TestRightSideChangesItsOwnEntry(reset_on_type_switch);
	}

	TestRemoveAndClear();
	TestRuleChangeMovesTheMatch();
	TestMatchBesideWriters();
	return 0;
}
