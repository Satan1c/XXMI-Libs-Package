// Pools keyed by filters: the store, Pool->Match(x) and what is rejected with a warning.
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

struct Fixture {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	ScriptProgram list;

	Fixture()
	{
		env.pools[L"poolf"].name = L"PoolF";
		env.pools[L"poolr"].name = L"PoolR";
		env.filter_pools.insert(L"poolf");
		env.filters[L"filtera"].name = L"FilterA";
		env.filters[L"filterb"].name = L"FilterB";
		env.filters[L"filternokey"].name = L"FilterNoKey";
		env.filters[L"filternokey"].match_key = false;
		env.resources[L"resourcea"].name = L"ResourceA";
		env.resources[L"resourceb"].name = L"ResourceB";
		state.config.user_config = L"user";
	}

	bool Copy(const std::wstring &key, const std::wstring &value)
	{
		return ParseResourceCopyTargetDirective(section, key.c_str(), value, &ini_namespace, list, env, factory);
	}

	bool Warned(const wchar_t *part) const
	{
		for (const RecordedWarning &warning : env.warnings) {
			if (warning.message.find(part) != std::wstring::npos)
				return true;
		}

		return false;
	}
};

}

static void TestStoreByReference()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolf[filtera]", L"ref resourcea"));
	EXPECT_TRUE(f.Copy(L"poolf[filterb]", L"resourceb"));
	EXPECT_EQ(f.factory.filter_pool_stores.size(), 2u);

	const FilterPoolStoreSpec &first = f.factory.filter_pool_stores[0];
	EXPECT_TRUE(first.dst.pool == &f.env.pools[L"poolf"]);
	EXPECT_TRUE(first.dst.pool_filter == &f.env.filters[L"filtera"]);
	EXPECT_TRUE(first.resource == &f.env.resources[L"resourcea"]);
	EXPECT_TRUE(f.factory.filter_pool_stores[1].resource == &f.env.resources[L"resourceb"]);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestStoreAsksForFlags()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolf[filtera]", L"ref resourcea"));
	EXPECT_EQ(f.env.resources[L"resourcea"].requested.size(), 1u);
}

static void TestNullRemovesAnEntry()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolf[filtera]", L"null"));
	EXPECT_EQ(f.factory.filter_pool_stores.size(), 1u);
	EXPECT_TRUE(f.factory.filter_pool_stores[0].resource == nullptr);
	EXPECT_TRUE(f.factory.filter_pool_stores[0].dst.pool_filter == &f.env.filters[L"filtera"]);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestStoreRejectsCopy()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"copy resourcea"));
	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"copy_desc resourcea"));
	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"ref mono resourcea"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
	EXPECT_EQ(f.env.warnings.size(), 3u);
	EXPECT_TRUE(f.Warned(L"use ref"));
}

static void TestStoreRejectsCopyDesc()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"copy_desc resourcea"));
	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"ref copy_desc resourcea"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
	EXPECT_EQ(f.env.warnings.size(), 2u);
	EXPECT_TRUE(f.Warned(L"use ref"));
}

static void TestStoreRejectsOtherSources()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"ps-t0"));
	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"poolr"));
	EXPECT_FALSE(f.Copy(L"poolf[filtera]", L"poolf->match(ps-t0)"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
	EXPECT_TRUE(f.Warned(L"stores a custom resource"));
}

static void TestKeyNeedsAHashOrDhash()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf[filternokey]", L"ref resourcea"));
	EXPECT_TRUE(f.Warned(L"needs match_hash or match_dhash"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
}

static void TestKeysAreFilters()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf[0]", L"ref resourcea"));
	EXPECT_FALSE(f.Copy(L"poolf[resourcea]", L"ref resourceb"));
	EXPECT_TRUE(f.Warned(L"keyed by filters"));

	EXPECT_FALSE(f.Copy(L"poolf[*]", L"null"));
	EXPECT_FALSE(f.Copy(L"poolf[0:2]", L"null"));
	EXPECT_TRUE(f.Warned(L"no index range"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
}

static void TestFilterKeyOnOtherPoolTypes()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolr[filtera]", L"ref resourcea"));
	EXPECT_TRUE(f.Warned(L"pool_index_type = filter"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
}

static void TestFilterKeyIsWriteOnly()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"resourcea", L"poolf[filtera]"));
	EXPECT_TRUE(f.Warned(L"A resource under a filter key of pool PoolF can only be assigned to"));
	EXPECT_TRUE(f.Warned(L"or a variable with $PoolF[Filter.Name]"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestMatchAsASource()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t0", L"poolf->match(ps-t0)"));
	EXPECT_EQ(f.factory.copies.size(), 1u);

	const ParsedResourceTarget &src = f.factory.copies[0].src;
	EXPECT_TRUE(src.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(src.spec.pool_match);
	EXPECT_TRUE(src.pool == &f.env.pools[L"poolf"]);
	EXPECT_TRUE(src.member_args[0].resource != nullptr);
	EXPECT_TRUE((f.factory.copies[0].options & ResourceCopyOptions::REFERENCE) != 0);
	EXPECT_TRUE(f.env.warnings.empty());
}

static std::wstring NestedMatch(const size_t levels)
{
	std::wstring text;

	for (size_t i = 0; i < levels; i++)
		text += L"poolf->match(";
	text += L"ps-t0";
	text.append(levels, L')');

	return text;
}

static void TestNestedMatchIsCapped()
{
	{
		Fixture f;

		EXPECT_TRUE(f.Copy(L"ps-t0", NestedMatch(kMaxResourceTargetNesting)));
		EXPECT_TRUE(f.env.warnings.empty());
	}

	// One level too deep is rejected with the section named, and so is a hostile depth:
	for (const size_t levels : {kMaxResourceTargetNesting + 1, size_t(5000)}) {
		Fixture f;
		const std::wstring text = NestedMatch(levels);

		f.env.SetLine(section, &text);

		EXPECT_FALSE(f.Copy(L"ps-t0", text));
		EXPECT_TRUE(f.Warned(L"Resource targets are nested too deeply"));
		EXPECT_TRUE(f.Warned(section));
		EXPECT_TRUE(f.factory.copies.empty());
	}

	// The depth is per target: a rejected one does not count against the next:
	{
		Fixture f;

		EXPECT_FALSE(f.Copy(L"ps-t0", NestedMatch(kMaxResourceTargetNesting + 1)));
		EXPECT_TRUE(f.Copy(L"ps-t0", NestedMatch(kMaxResourceTargetNesting)));
	}
}

static void TestMatchTakesAResourceOperand()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"resourceb", L"poolf->match(resourcea)"));
	EXPECT_TRUE(f.Copy(L"ps-t1", L"ref poolf->match(vs-t3)"));
	EXPECT_EQ(f.factory.copies.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMatchOnOtherPoolTypes()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolr->match(ps-t0)"));
	EXPECT_TRUE(f.Warned(L"pool_index_type = filter"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestMatchIsReadOnly()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf->match(ps-t0)", L"ref resourcea"));
	EXPECT_TRUE(f.Warned(L"Cannot assign"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestMatchOnAnIndexedElementIsNotPoolMatch()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf[0]->match(ps-t0)"));
	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf[filtera]->match(ps-t0)"));
	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf[0]->match(filterb)"));
	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf[filtera]->match(filterb)"));
	EXPECT_TRUE(f.Warned(L"has no entry to match"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestMatchNeedsAnOperand()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf->match()"));
	EXPECT_FALSE(f.Copy(L"ps-t0", L"poolf->match(ps-t0"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestMatchIsRejectedWhereItCannotWait()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"ps-t[filtera]", L"ref poolf->match(ps-t0)"));
	EXPECT_FALSE(f.Copy(L"ps-t[0:2]", L"ref poolf->match(ps-t0)"));
	EXPECT_TRUE(f.Warned(L"slot filter or a range"));
	EXPECT_TRUE(f.factory.slot_filters.empty());
	EXPECT_TRUE(f.factory.slot_ranges.empty());
}

static void TestFilterPoolsStayOutOfPoolCopies()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolr", L"poolf"));
	EXPECT_FALSE(f.Copy(L"poolf", L"poolr"));
	EXPECT_TRUE(f.Warned(L"cannot be copied"));
	EXPECT_TRUE(f.factory.pool_copies.empty());
}

static void TestFilterPoolTakesNoPlainResource()
{
	Fixture f;

	EXPECT_FALSE(f.Copy(L"poolf", L"ref resourcea"));
	EXPECT_TRUE(f.Warned(L"Cannot copy a resource into filter pool"));
	EXPECT_TRUE(f.factory.copies.empty());
}

static void TestPoolNullStillResets()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolf", L"null"));
	EXPECT_EQ(f.factory.pool_copies.size(), 1u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestDynamicIndexOnOtherPoolsIsUnchanged()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t0", L"poolr[$i]"));
	EXPECT_EQ(f.factory.copies.size(), 1u);
	EXPECT_TRUE(f.env.warnings.empty());
}

int main()
{
	TestStoreByReference();
	TestStoreAsksForFlags();
	TestNullRemovesAnEntry();
	TestStoreRejectsCopy();
	TestStoreRejectsCopyDesc();
	TestStoreRejectsOtherSources();
	TestKeyNeedsAHashOrDhash();
	TestKeysAreFilters();
	TestFilterKeyOnOtherPoolTypes();
	TestFilterKeyIsWriteOnly();
	TestMatchAsASource();
	TestNestedMatchIsCapped();
	TestMatchTakesAResourceOperand();
	TestMatchOnOtherPoolTypes();
	TestMatchIsReadOnly();
	TestMatchOnAnIndexedElementIsNotPoolMatch();
	TestMatchNeedsAnOperand();
	TestMatchIsRejectedWhereItCannotWait();
	TestFilterPoolsStayOutOfPoolCopies();
	TestFilterPoolTakesNoPlainResource();
	TestPoolNullStillResets();
	TestDynamicIndexOnOtherPoolsIsUnchanged();
	return 0;
}
