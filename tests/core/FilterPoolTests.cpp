// The FILTER pool key table: order rules, replace and remove, shared hashes and the one dhash read per call.
#include "Core/FilterMatch.h"
#include "tests/test_support.h"

#include <atomic>
#include <thread>
#include <vector>

using namespace xxmi::core;

namespace {

struct Rig {
	std::vector<FilterRules> filters;
	uint64_t revision = 1;
	uint64_t dhash = 0;
	int dhash_reads = 0;

	uint32_t AddHashes(const std::vector<uint64_t> &hashes, const int priority = 0)
	{
		FilterRules rules;
		rules.hashes = hashes;
		rules.priority = priority;
		return Add(rules);
	}

	uint32_t AddDhash(const uint64_t target, const int priority = 0)
	{
		FilterRules rules;
		rules.dhashes = { target };
		rules.priority = priority;
		return Add(rules);
	}

	uint32_t Add(const FilterRules &rules)
	{
		filters.push_back(rules);
		return static_cast<uint32_t>(filters.size() - 1);
	}

	static FilterRulesPtr Get(const void *context, const uint32_t key)
	{
		const Rig *rig = static_cast<const Rig *>(context);
		return key < rig->filters.size() ? std::make_shared<const FilterRules>(rig->filters[key]) : nullptr;
	}

	static bool ReadDhash(void *context, uint64_t &out)
	{
		Rig *rig = static_cast<Rig *>(context);
		rig->dhash_reads++;
		out = rig->dhash;
		return true;
	}

	FilterPoolRules Rules() { return FilterPoolRules{ Get, this }; }

	void Store(FilterPoolTable &table, const uint32_t key, const uint32_t value) { table.Store(Rules(), revision, key, value); }
	bool Remove(FilterPoolTable &table, const uint32_t key) { return table.Remove(Rules(), revision, key); }

	// Returns the matched value, or -1.
	int Match(const FilterPoolTable &table, const uint32_t hash)
	{
		FilterPoolProbe probe;
		probe.has_resource = true;
		probe.resource.hash = hash;
		probe.resource.type = FuzzyResourceType::TEXTURE2D;
		probe.resource.desc.Width = 1024;
		probe.resource.desc.Height = 512;
		probe.resource.desc.Format = 98;
		probe.resolution = FuzzyResolution(1920, 1080);
		probe.dhash = DhashSource{ ReadDhash, this };

		uint32_t value = 0;
		return table.Match(Rules(), revision, probe, value) ? static_cast<int>(value) : -1;
	}
};

}

static void TestHashPicksEntry()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x11 }), 100);
	rig.Store(table, rig.AddHashes({ 0x22 }), 200);

	EXPECT_EQ(rig.Match(table, 0x11), 100);
	EXPECT_EQ(rig.Match(table, 0x22), 200);
	EXPECT_EQ(rig.Match(table, 0x33), -1);
	EXPECT_EQ(rig.Match(table, 0), -1);
}

static void TestHighHashes()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x80000001ull, 0xFFFFFFFFull }), 7);
	rig.Store(table, rig.AddHashes({ 0x100000001ull }), 8);

	EXPECT_EQ(rig.Match(table, 0x80000001u), 7);
	EXPECT_EQ(rig.Match(table, 0xFFFFFFFFu), 7);
	EXPECT_EQ(rig.Match(table, 1), -1);
}

static void TestSameHashInTwoFilters()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x11 }), 1);
	rig.Store(table, rig.AddHashes({ 0x11 }), 2);

	EXPECT_EQ(rig.Match(table, 0x11), 1);

	FilterPoolTable reversed;
	rig.Store(reversed, 1, 2);
	rig.Store(reversed, 0, 1);
	EXPECT_EQ(rig.Match(reversed, 0x11), 2);
}

static void TestPriorityBeatsHash()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x11 }, 0), 1);
	rig.Store(table, rig.AddDhash(0, 5), 2);

	EXPECT_EQ(rig.Match(table, 0x11), 2);
}

static void TestExactHashBeatsDhashAtEqualPriority()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddDhash(0), 1);
	rig.Store(table, rig.AddHashes({ 0x11 }), 2);

	EXPECT_EQ(rig.Match(table, 0x11), 2);
	EXPECT_EQ(rig.Match(table, 0x12), 1);
}

static void TestSmallerDhashDistanceWins()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddDhash(0xFF), 1);
	rig.Store(table, rig.AddDhash(0x03), 2);
	rig.Store(table, rig.AddDhash(0x01), 3);
	rig.dhash = 0x10;

	EXPECT_EQ(rig.Match(table, 0x50), 3);
}

static void TestEarlierEntryWinsTie()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddDhash(0x01), 1);
	rig.Store(table, rig.AddDhash(0x02), 2);
	rig.dhash = 0x10;

	EXPECT_EQ(rig.Match(table, 0x50), 1);
}

static void TestDhashReadOncePerCall()
{
	Rig rig;
	FilterPoolTable table;
	for (uint64_t i = 0; i < 20; i++)
		rig.Store(table, rig.AddDhash(i + 1), static_cast<uint32_t>(i));
	rig.dhash = 0x10;

	rig.Match(table, 0x50);
	EXPECT_EQ(rig.dhash_reads, 1);

	rig.Match(table, 0x50);
	EXPECT_EQ(rig.dhash_reads, 2);
}

static void TestHashHitSkipsDhash()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x11 }), 1);
	rig.Store(table, rig.AddDhash(0), 2);

	EXPECT_EQ(rig.Match(table, 0x11), 1);
	EXPECT_EQ(rig.dhash_reads, 0);
}

static void TestReplaceKeepsPosition()
{
	Rig rig;
	FilterPoolTable table;
	const uint32_t first = rig.AddHashes({ 0x11 });
	const uint32_t second = rig.AddHashes({ 0x11 });
	rig.Store(table, first, 1);
	rig.Store(table, second, 2);
	rig.Store(table, first, 9);

	EXPECT_EQ(table.Size(), 2u);
	EXPECT_EQ(rig.Match(table, 0x11), 9);
}

static void TestRemoveAndClear()
{
	Rig rig;
	FilterPoolTable table;
	const uint32_t first = rig.AddHashes({ 0x11 });
	rig.Store(table, first, 1);
	rig.Store(table, rig.AddHashes({ 0x11 }), 2);

	EXPECT_TRUE(rig.Remove(table, first));
	EXPECT_FALSE(rig.Remove(table, first));
	EXPECT_EQ(rig.Match(table, 0x11), 2);

	table.Clear();
	EXPECT_EQ(table.Size(), 0u);
	EXPECT_EQ(rig.Match(table, 0x11), -1);
}

static void TestFind()
{
	Rig rig;
	FilterPoolTable table;
	const uint32_t key = rig.AddHashes({ 0x11 });
	rig.Store(table, key, 4);

	uint32_t value = 0;
	EXPECT_TRUE(table.Find(key, value));
	EXPECT_EQ(value, 4u);
	EXPECT_FALSE(table.Find(key + 1, value));
}

static void TestRuleChangeNeedsRevision()
{
	Rig rig;
	FilterPoolTable table;
	const uint32_t key = rig.AddHashes({ 0x11 });
	rig.Store(table, key, 1);
	EXPECT_EQ(rig.Match(table, 0x11), 1);

	rig.filters[key].hashes = { 0x22 };
	rig.revision++;

	// A stale index is not trusted; the entries are checked in order.
	EXPECT_EQ(rig.Match(table, 0x11), -1);
	EXPECT_EQ(rig.Match(table, 0x22), 1);

	table.Refresh(rig.Rules(), rig.revision);
	EXPECT_EQ(rig.Match(table, 0x11), -1);
	EXPECT_EQ(rig.Match(table, 0x22), 1);
}

static void TestRegistryIds()
{
	FilterObjectRegistry registry;
	int first = 0;
	int second = 0;

	EXPECT_EQ(registry.IdOf(&first), 0u);
	EXPECT_EQ(registry.IdOf(&second), 1u);
	EXPECT_EQ(registry.IdOf(&first), 0u);

	const auto before = registry.Snapshot();
	int third = 0;
	EXPECT_EQ(registry.IdOf(&third), 2u);
	EXPECT_EQ(before->size(), 2u);
	EXPECT_EQ(registry.Snapshot()->size(), 3u);
}

// Stores and removals race with matches; a match must still return a stored value or none.
static void TestMatchBesideWriters()
{
	Rig rig;
	for (uint32_t i = 1; i <= 64; i++)
		rig.AddHashes({ i });

	FilterPoolTable table;
	std::atomic<bool> stop = false;
	std::atomic<int> bad = 0;

	std::vector<std::thread> readers;
	for (int i = 0; i < 2; i++) {
		readers.emplace_back([&] {
			Rig local = rig;
			while (!stop) {
				const int found = local.Match(table, 7);
				if (found != -1 && found != 700)
					bad++;
			}
		});
	}

	for (int round = 0; round < 2000; round++) {
		rig.Store(table, 6, 700);
		rig.Remove(table, 6);
	}

	stop = true;
	for (std::thread &reader : readers)
		reader.join();

	EXPECT_EQ(bad.load(), 0);
}

static void TestResetPoolKeys()
{
	Rig rig;
	FilterPoolTable table;
	rig.Store(table, rig.AddHashes({ 0x11 }), 1);

	PoolIndex index;
	reset_pool_keys(index, table);

	EXPECT_EQ(table.Size(), 0u);
	EXPECT_EQ(rig.Match(table, 0x11), -1);
}

static void TestEmptySourceAndEmptyTable()
{
	Rig rig;
	FilterPoolTable table;
	EXPECT_EQ(rig.Match(table, 0x11), -1);

	rig.Store(table, rig.AddHashes({ 0x11 }), 1);

	const FilterPoolProbe probe;
	uint32_t value = 0;
	EXPECT_FALSE(table.Match(rig.Rules(), rig.revision, probe, value));
}

static void TestManyEntries()
{
	Rig rig;
	FilterPoolTable table;
	for (uint32_t i = 1; i <= 2000; i++)
		rig.Store(table, rig.AddHashes({ i }), i);

	EXPECT_EQ(rig.Match(table, 1), 1);
	EXPECT_EQ(rig.Match(table, 1500), 1500);
	EXPECT_EQ(rig.Match(table, 2000), 2000);
	EXPECT_EQ(rig.Match(table, 2001), -1);
}

int main()
{
	TestHashPicksEntry();
	TestHighHashes();
	TestSameHashInTwoFilters();
	TestPriorityBeatsHash();
	TestExactHashBeatsDhashAtEqualPriority();
	TestSmallerDhashDistanceWins();
	TestEarlierEntryWinsTie();
	TestDhashReadOncePerCall();
	TestHashHitSkipsDhash();
	TestReplaceKeepsPosition();
	TestRemoveAndClear();
	TestFind();
	TestRuleChangeNeedsRevision();
	TestRegistryIds();
	TestMatchBesideWriters();
	TestResetPoolKeys();
	TestEmptySourceAndEmptyTable();
	TestManyEntries();
	return 0;
}
