#include "Core/State/CoreState.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

ParsedResourceTarget Target(RecordingParseEnvironment &env, const std::wstring &text, const bool is_source)
{
	ParsedResourceTarget target;
	EXPECT_TRUE(ParseResourceTarget(text.c_str(), is_source, &ini_namespace, nullptr, true, true, env, &target));

	return target;
}

void AddObjects(RecordingParseEnvironment &env)
{
	env.pools[L"poolfoo"].name = L"PoolFoo";
	env.pools[L"poolbar"].name = L"PoolBar";
	env.resources[L"resourcefoo"].name = L"ResourceFoo";
}

bool SlotFilter(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst,
		const std::wstring &src, const ResourceCopyOptions options = ResourceCopyOptions::INVALID)
{
	return ParseSlotFilterOperation(section, &ini_namespace, Target(env, dst, false), Target(env, src, true), options, env,
			factory) != nullptr;
}

bool SlotRange(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst,
		const std::wstring &src, const ResourceCopyOptions options = ResourceCopyOptions::INVALID)
{
	return ParseSlotRangeOperation(section, &ini_namespace, Target(env, dst, false), Target(env, src, true), options, env,
			factory) != nullptr;
}

bool PoolRange(RecordingParseEnvironment &env, RecordingCommandFactory &factory, const std::wstring &dst,
		const std::wstring &src, const ResourceCopyOptions options = ResourceCopyOptions::INVALID)
{
	return ParsePoolRangeOperation(section, &ini_namespace, Target(env, dst, false), Target(env, src, true), options, env,
			factory) != nullptr;
}

}

static void TestSlotFilterOnlyForPixelShaderResources()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(!SlotFilter(env, factory, L"vs-t0", L"resourcefoo"));
	EXPECT_TRUE(!SlotFilter(env, factory, L"o0", L"resourcefoo"));
	EXPECT_TRUE(factory.slot_filters.empty());
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[0].message
			== L"Work in progress - slot filtering is only supported for ps-t slots\n - [CommandListTest] @ [mod]\n");
}

static void TestSlotFilterDefaults()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(SlotFilter(env, factory, L"ps-t0", L"resourcefoo"));
	EXPECT_EQ(factory.slot_filters.size(), 1u);
	EXPECT_TRUE(factory.slot_filters[0].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(factory.slot_filters[0].dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE);
	EXPECT_EQ(factory.slot_filters[0].dst.spec.max_slot, 128u);
	EXPECT_EQ(env.resources[L"resourcefoo"].requested.size(), 1u);

	EXPECT_TRUE(SlotFilter(env, factory, L"ps-t0", L"vb1"));
	EXPECT_TRUE(factory.slot_filters[1].options == ResourceCopyOptions::COPY);

	EXPECT_TRUE(SlotFilter(env, factory, L"ps-t0", L"resourcefoo", ResourceCopyOptions::COPY));
	EXPECT_TRUE(factory.slot_filters[2].options == ResourceCopyOptions::COPY);
	EXPECT_EQ(env.resources[L"resourcefoo"].requested.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestSlotRangeDefaultsAndPropagation()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(SlotRange(env, factory, L"ps-t[$a:$b]", L"null"));
	EXPECT_TRUE(factory.slot_ranges[0].options == ResourceCopyOptions::REFERENCE);
	EXPECT_TRUE(env.propagated_pools.empty());

	EXPECT_TRUE(SlotRange(env, factory, L"ps-t[$a:$b]", L"poolfoo[$c:$d]"));
	EXPECT_TRUE(factory.slot_ranges[1].options == ResourceCopyOptions::REFERENCE);
	EXPECT_EQ(env.pool_usage_requests.size(), 1u);
	EXPECT_TRUE(env.propagated_pools[0] == L"PoolFoo");

	EXPECT_TRUE(SlotRange(env, factory, L"poolbar[$c:$d]", L"ps-t[$a:$b]"));
	EXPECT_TRUE(factory.slot_ranges[2].options == ResourceCopyOptions::COPY);
	EXPECT_EQ(env.pool_usage_requests.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestSlotRangeRejectsMismatchedSides()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(!SlotRange(env, factory, L"ps-t[$a:$b]", L"vb1"));
	EXPECT_TRUE(!SlotRange(env, factory, L"resourcefoo", L"ps-t[$a:$b]"));
	EXPECT_TRUE(!SlotRange(env, factory, L"poolfoo", L"ps-t[$a:$b]"));
	EXPECT_TRUE(factory.slot_ranges.empty());

	EXPECT_EQ(env.warnings.size(), 3u);
	EXPECT_TRUE(env.warnings[0].message
			== L"Slot range destination needs a pool, custom resource or null source\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(env.warnings[1].message
			== L"Slot range source needs a pool destination\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(env.warnings[2].message
			== L"A pool opposite a slot range needs explicit bounds\n - [CommandListTest] @ [mod]\n");
}

static void TestSlotRangeRefusedPropagation()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);
	env.pool_accepts_usage = false;

	EXPECT_TRUE(!SlotRange(env, factory, L"ps-t[$a:$b]", L"poolfoo[$c:$d]"));
	EXPECT_TRUE(factory.slot_ranges.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
			== L"Slot range source has incompatible bind flags\n - [CommandListTest] @ [mod]\n");
}

static void TestPoolRange()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(PoolRange(env, factory, L"poolbar[$a:$b]", L"poolfoo[$c:$d]"));
	EXPECT_TRUE(factory.pool_ranges[0].options == ResourceCopyOptions::COPY);
	EXPECT_TRUE(env.deferred_flags.empty());

	EXPECT_TRUE(PoolRange(env, factory, L"poolbar[$a:$b]", L"poolfoo[$c:$d]", ResourceCopyOptions::REFERENCE));
	EXPECT_TRUE(factory.pool_ranges[1].options == ResourceCopyOptions::REFERENCE);
	EXPECT_EQ(env.pool_usage_requests.size(), 1u);
	EXPECT_EQ(env.deferred_flags.size(), 1u);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestPoolRangeRejections()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	AddObjects(env);

	EXPECT_TRUE(!PoolRange(env, factory, L"poolbar[$a:$b]", L"null"));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message
			== L"A pool range pairs only with a slot range or another pool range\n - [CommandListTest] @ [mod]\n");

	env.pool_accepts_usage = false;
	EXPECT_TRUE(!PoolRange(env, factory, L"poolbar[$a:$b]", L"poolfoo[$c:$d]", ResourceCopyOptions::REFERENCE));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[1].message
			== L"Pool range source has incompatible bind flags\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(env.deferred_flags.empty());

	env.pool_accepts_usage = true;
	env.pool_has_template = false;
	EXPECT_TRUE(!PoolRange(env, factory, L"poolbar[$a:$b]", L"poolfoo[$c:$d]", ResourceCopyOptions::REFERENCE));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(factory.pool_ranges.empty());
}

int main()
{
	TestSlotFilterOnlyForPixelShaderResources();
	TestSlotFilterDefaults();
	TestSlotRangeDefaultsAndPropagation();
	TestSlotRangeRejectsMismatchedSides();
	TestSlotRangeRefusedPropagation();
	TestPoolRange();
	TestPoolRangeRejections();
	return 0;
}
