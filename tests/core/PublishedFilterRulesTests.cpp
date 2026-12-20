// A filter copied from a command list while another thread evaluates it must not tear the reader's rules.
#include "Core/FilterMatch.h"
#include "tests/test_support.h"

#include <atomic>
#include <thread>

using namespace xxmi::core;

static constexpr size_t kHashCount = 2000;
static constexpr int kCopies = 3000;

static FilterRules rules_of_hashes(const uint64_t value)
{
	FilterRules rules;
	rules.hashes.assign(kHashCount, value);
	return rules;
}

static bool all_hashes_equal(const FilterRules &rules)
{
	if (rules.hashes.size() != kHashCount)
		return false;

	for (const uint64_t hash : rules.hashes) {
		if (hash != rules.hashes.front())
			return false;
	}

	return true;
}

int main()
{
	// Before the first publish the parsed rules are the ones read:
	{
		const FilterRules parsed = rules_of_hashes(7);
		PublishedFilterRules published;

		EXPECT_EQ(published.Get(parsed)->hashes.front(), uint64_t(7));
	}

	// A publish replaces them, and a snapshot taken earlier keeps its own content:
	{
		const FilterRules parsed = rules_of_hashes(7);
		PublishedFilterRules published;
		const auto before = published.Get(parsed);

		published.Publish(std::make_shared<const FilterRules>(rules_of_hashes(9)));

		EXPECT_EQ(published.Get(parsed)->hashes.front(), uint64_t(9));
		EXPECT_EQ(before->hashes.front(), uint64_t(7));
	}

	// A reader sees one complete rule set while a writer swaps two of them:
	{
		const FilterRules parsed = rules_of_hashes(1);
		PublishedFilterRules published;
		std::atomic<bool> torn{false};
		std::atomic<bool> done{false};

		std::thread reader([&] {
			while (!done) {
				if (!all_hashes_equal(*published.Get(parsed)))
					torn = true;
			}
		});

		for (int i = 0; i < kCopies; i++)
			published.Publish(std::make_shared<const FilterRules>(rules_of_hashes(2 + i % 2)));

		done = true;
		reader.join();
		EXPECT_FALSE(torn);
	}

	return 0;
}
