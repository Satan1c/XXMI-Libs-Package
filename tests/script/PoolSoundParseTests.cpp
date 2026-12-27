// Sounds as pool elements: which lines store one, and what stays a resource copy or a warning.
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

struct Fixture {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	ScriptProgram list;

	Fixture()
	{
		env.pools[L"poolfoo"].name = L"PoolFoo";
		env.pools[L"poolstatic"].name = L"PoolStatic";
		env.static_pools.insert(L"poolstatic");
		env.pools[L"poolf"].name = L"PoolF";
		env.filter_pools.insert(L"poolf");
		env.filters[L"filtera"].name = L"FilterA";
		env.resources[L"resourcea"].name = L"ResourceA";
		env.sounds[L"soundfoo"].name = L"soundfoo";
		env.sounds[L"soundbar"].name = L"soundbar";
		core_state().config.user_config = L"user";
	}

	bool Copy(const std::wstring &key, const std::wstring &value)
	{
		return ParseResourceCopyTargetDirective(section, key.c_str(), value, &ini_namespace, list, env, factory);
	}
};

}

static void TestStoreUnderAnIndexExpression()
{
	for (const wchar_t *value : {L"soundfoo", L"ref soundfoo", L"reference soundfoo"}) {
		Fixture f;

		EXPECT_TRUE(f.Copy(L"poolfoo[$i + 1]", value));
		EXPECT_EQ(f.factory.pool_sounds.size(), 1u);

		const PoolSoundSpec &store = f.factory.pool_sounds[0];
		EXPECT_TRUE(store.sound == &f.env.sounds[L"soundfoo"]);
		EXPECT_TRUE(store.dst.pool == &f.env.pools[L"poolfoo"]);
		EXPECT_EQ(EvaluateParsed(*store.dst.pool_dynamic_index), 4.0f);
		EXPECT_TRUE(f.env.warnings.empty());
	}
}

static void TestStoreInAStaticPool()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolstatic[2]", L"soundbar"));
	EXPECT_EQ(f.factory.pool_sounds.size(), 1u);
	EXPECT_TRUE(f.factory.pool_sounds[0].sound == &f.env.sounds[L"soundbar"]);
	EXPECT_EQ(f.factory.pool_sounds[0].dst.static_pool_index.value(), 2.0f);
}

static void TestStoreInEveryElement()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolfoo[*]", L"soundfoo"));
	EXPECT_EQ(f.factory.pool_sounds.size(), 1u);
	EXPECT_TRUE(f.factory.pool_sounds[0].dst.spec.type == ResourceCopyTargetType::POOL);
}

static void TestStoreUnderAFilter()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolf[filtera]", L"ref soundfoo"));
	EXPECT_EQ(f.factory.pool_sounds.size(), 1u);
	EXPECT_TRUE(f.factory.pool_sounds[0].dst.pool_filter == &f.env.filters[L"filtera"]);
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestNamespacedSoundIsStoredFirst()
{
	Fixture f;
	f.env.sounds[L"sound\\mod\\foo"].name = L"own";

	EXPECT_TRUE(f.Copy(L"poolfoo[$i]", L"soundfoo"));
	EXPECT_TRUE(f.factory.pool_sounds[0].sound == &f.env.sounds[L"sound\\mod\\foo"]);
}

static void TestOnlyElementsTakeASound()
{
	const wchar_t *const keys[] = {L"resourcea", L"ps-t0", L"poolfoo", L"poolfoo[$a:$b]", L"$poolfoo[$i]"};

	for (const wchar_t *key : keys) {
		Fixture f;

		EXPECT_TRUE(!f.Copy(key, L"soundfoo"));
		EXPECT_TRUE(f.factory.pool_sounds.empty());
	}
}

static void TestASoundIsOnlyLinked()
{
	for (const wchar_t *value : {L"copy soundfoo", L"soundfoo soundbar", L"ref soundmissing"}) {
		Fixture f;

		EXPECT_TRUE(!f.Copy(L"poolfoo[$i]", value));
		EXPECT_TRUE(f.factory.pool_sounds.empty());
	}
}

static void TestOtherSourcesStayResourceCopies()
{
	for (const wchar_t *value : {L"ref resourcea", L"null", L"poolfoo[$a]"}) {
		Fixture f;

		EXPECT_TRUE(f.Copy(L"poolfoo[$i]", value));
		EXPECT_EQ(f.factory.copies.size(), 1u);
		EXPECT_TRUE(f.factory.pool_sounds.empty());
		EXPECT_TRUE(f.env.warnings.empty());
	}
}

int main()
{
	TestStoreUnderAnIndexExpression();
	TestStoreInAStaticPool();
	TestStoreInEveryElement();
	TestStoreUnderAFilter();
	TestNamespacedSoundIsStoredFirst();
	TestOnlyElementsTakeASound();
	TestASoundIsOnlyLinked();
	TestOtherSourcesStayResourceCopies();

	return 0;
}
