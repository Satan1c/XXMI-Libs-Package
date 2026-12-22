// The filter evaluation: option order, AND semantics, the dhash list and the legacy no-option behaviour.
#include "Core/FilterMatch.h"
#include "tests/test_support.h"

using namespace xxmi::core;

namespace {

struct DhashProbe {
	bool available = true;
	uint64_t value = 0;
	int calls = 0;
};

bool ReadProbe(void *context, uint64_t &dhash)
{
	DhashProbe *probe = static_cast<DhashProbe *>(context);
	probe->calls++;
	dhash = probe->value;
	return probe->available;
}

FilterResource Texture(const uint32_t hash = 0x80000001u)
{
	FilterResource resource;
	resource.hash = hash;
	resource.type = FuzzyResourceType::TEXTURE2D;
	resource.desc.Width = 1024;
	resource.desc.Height = 512;
	resource.desc.Format = 98;
	return resource;
}

FuzzyMatch Equal(const uint32_t value)
{
	FuzzyMatch match;
	match.op = FuzzyMatchOp::EQUAL;
	match.val = value;
	return match;
}

FilterResult Evaluate(const FilterRules &rules, const FilterResource &resource, DhashProbe &probe, const DrawCallCounts *draw = nullptr)
{
	return EvaluateFilter(rules, resource, draw, FuzzyResolution(1920, 1080), DhashSource{ReadProbe, &probe});
}

}

static void TestHashList()
{
	DhashProbe probe;
	FilterRules rules;
	rules.hashes = {0x1234, 0x80000001u};

	const FilterResult result = Evaluate(rules, Texture(0x80000001u), probe);
	EXPECT_TRUE(result.matched);
	EXPECT_TRUE(result.by_hash);

	EXPECT_FALSE(Evaluate(rules, Texture(0x5555), probe).matched);

	// A resource without a hash never matches a hash list, even for a listed zero.
	rules.hashes = {0};
	EXPECT_FALSE(Evaluate(rules, Texture(0), probe).matched);
	EXPECT_EQ(probe.calls, 0);
}

static void TestDescriptionOptions()
{
	DhashProbe probe;
	FilterRules rules;
	rules.resource.Width = Equal(1024);
	rules.resource.Format = Equal(98);
	EXPECT_TRUE(Evaluate(rules, Texture(), probe).matched);
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).by_hash);

	rules.resource.Format = Equal(99);
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);

	FilterRules buffer_only;
	buffer_only.resource.set_resource_type(FuzzyResourceType::BUFFER);
	EXPECT_FALSE(Evaluate(buffer_only, Texture(), probe).matched);
}

static void TestAllOptionsMustMatch()
{
	DhashProbe probe;
	FilterRules rules;
	rules.hashes = {0x80000001u};
	rules.resource.Width = Equal(2048);
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);

	rules.resource.Width = Equal(1024);
	EXPECT_TRUE(Evaluate(rules, Texture(), probe).matched);
}

static void TestDrawCallOptions()
{
	DhashProbe probe;
	FilterRules rules;
	rules.draw.has_draw_context_match = true;
	rules.draw.match_index_count = Equal(300);

	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);

	DrawCallCounts counts;
	counts.IndexCount = 300;
	EXPECT_TRUE(Evaluate(rules, Texture(), probe, &counts).matched);

	counts.IndexCount = 301;
	EXPECT_FALSE(Evaluate(rules, Texture(), probe, &counts).matched);
}

static void TestDhashIsLastAndLazy()
{
	DhashProbe probe;
	probe.value = 0xff;

	FilterRules rules;
	rules.dhashes = {0xff};
	rules.resource.Width = Equal(1);
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);
	EXPECT_EQ(probe.calls, 0);

	rules.resource.Width = Equal(1024);
	const FilterResult result = Evaluate(rules, Texture(), probe);
	EXPECT_TRUE(result.matched);
	EXPECT_EQ(result.dhash_distance, 0u);
	EXPECT_EQ(probe.calls, 1);
}

static void TestDhashListUsesSmallestDistance()
{
	DhashProbe probe;
	probe.value = 0xff;

	FilterRules rules;
	rules.confidence = 0.9f;
	rules.dhashes = {0xffffffffffffff00ull, 0xf7, 0x1};
	FilterResult result = Evaluate(rules, Texture(), probe);
	EXPECT_TRUE(result.matched);
	EXPECT_EQ(result.dhash_distance, 1u);

	rules.dhashes = {0xffffffffffffff00ull};
	result = Evaluate(rules, Texture(), probe);
	EXPECT_FALSE(result.matched);
	EXPECT_EQ(result.dhash_distance, 64u);
	EXPECT_TRUE(result.has_dhash_distance);
}

static void TestConfidenceThreshold()
{
	EXPECT_EQ(MaxDhashDistance(0.75f), 16u);
	EXPECT_EQ(MaxDhashDistance(1.0f), 0u);
	EXPECT_EQ(MaxDhashDistance(0.0f), 64u);

	DhashProbe probe;
	probe.value = 0xffff;
	FilterRules rules;
	rules.dhashes = {0x0};
	rules.confidence = 0.75f;
	// A zero dhash is maximally different from a non-zero one.
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);

	rules.dhashes = {0xffff0000};
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);
	rules.dhashes = {0xfff0};
	EXPECT_TRUE(Evaluate(rules, Texture(), probe).matched);
}

static void TestUnavailableDhash()
{
	DhashProbe probe;
	probe.available = false;
	FilterRules rules;
	rules.dhashes = {0x1};
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);
}

static void TestLegacyZeroDhash()
{
	DhashProbe probe;
	FilterRules rules;
	rules.legacy_zero_dhash = true;

	// Only a resource whose dhash is zero is close enough to the default target of zero.
	probe.value = 0;
	EXPECT_TRUE(Evaluate(rules, Texture(), probe).matched);
	probe.value = 0xff;
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);
}

static void TestNoOptionsAndNever()
{
	DhashProbe probe;
	FilterRules rules;
	EXPECT_TRUE(Evaluate(rules, Texture(), probe).matched);
	EXPECT_EQ(probe.calls, 0);

	rules.never_matches = true;
	EXPECT_FALSE(Evaluate(rules, Texture(), probe).matched);
}

static void TestPriorityIsReturned()
{
	DhashProbe probe;
	FilterRules rules;
	rules.priority = -4;
	EXPECT_EQ(Evaluate(rules, Texture(), probe).priority, -4);
}

int main()
{
	TestHashList();
	TestDescriptionOptions();
	TestAllOptionsMustMatch();
	TestDrawCallOptions();
	TestDhashIsLastAndLazy();
	TestDhashListUsesSmallestDistance();
	TestConfidenceThreshold();
	TestUnavailableDhash();
	TestLegacyZeroDhash();
	TestNoOptionsAndNever();
	TestPriorityIsReturned();
	return 0;
}
