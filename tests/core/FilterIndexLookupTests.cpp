#include "../../Core/FilterIndexLookup.h"
#include "tests/test_support.h"

#include <vector>

using namespace xxmi::core;

namespace {

struct Candidate {
	bool matches;
	float filter_index;
};

using Candidates = std::vector<Candidate>;

bool MatchesFn(const Candidate &candidate)
{
	return candidate.matches;
}

float IndexFn(const Candidate &candidate)
{
	return candidate.filter_index;
}

bool Scan(FilterIndexLookup &lookup, const Candidates &candidates)
{
	return lookup.ScanBackwards(candidates, MatchesFn, IndexFn);
}

FilterIndexLookup Find(const Candidates &fuzzy, const Candidates &hash, int *hash_scans = nullptr)
{
	return FindFilterIndex(
		[&](FilterIndexLookup &lookup) { return Scan(lookup, fuzzy); },
		[&](FilterIndexLookup &lookup) {
			if (hash_scans)
				++*hash_scans;
			return Scan(lookup, hash);
		});
}

} // namespace

int main()
{
	// An exact hit returns the filter_index of the match:
	{
		const FilterIndexLookup lookup = Find({}, {{true, 3.0f}});

		EXPECT_TRUE(lookup.Found());
		EXPECT_TRUE(lookup.Value() == 3.0f);
	}

	// A fuzzy match wins over a hash match, and the hash scan never runs:
	{
		int hash_scans = 0;
		const FilterIndexLookup lookup = Find({{true, 2.0f}}, {{true, 5.0f}}, &hash_scans);

		EXPECT_TRUE(lookup.Value() == 2.0f);
		EXPECT_TRUE(hash_scans == 0);
	}

	// Fuzzy matches that set no filter_index fall through to the hash matches:
	{
		const FilterIndexLookup lookup = Find({{true, kNoFilterIndex}}, {{true, 5.0f}});

		EXPECT_TRUE(lookup.Value() == 5.0f);
		EXPECT_TRUE(lookup.any_match);
	}

	// A miss is 0.0:
	{
		const FilterIndexLookup lookup = Find({{false, 2.0f}}, {{false, 5.0f}});

		EXPECT_FALSE(lookup.Found());
		EXPECT_FALSE(lookup.any_match);
		EXPECT_TRUE(lookup.Value() == 0.0f);
	}

	// Matches without any filter_index are 1.0:
	{
		const FilterIndexLookup lookup = Find({}, {{true, kNoFilterIndex}, {true, kNoFilterIndex}});

		EXPECT_FALSE(lookup.Found());
		EXPECT_TRUE(lookup.Value() == 1.0f);
	}

	// Ties go to the last candidate, the highest priority, skipping non-matches and unset ones after it:
	{
		const FilterIndexLookup lookup = Find({}, {{true, 1.0f}, {true, 4.0f}, {false, 9.0f}, {true, kNoFilterIndex}});

		EXPECT_TRUE(lookup.Value() == 4.0f);
	}

	// A filter_index of zero is a hit, not a miss:
	{
		const FilterIndexLookup lookup = Find({}, {{true, 0.0f}});

		EXPECT_TRUE(lookup.Found());
		EXPECT_TRUE(lookup.Value() == 0.0f);
	}

	return 0;
}
