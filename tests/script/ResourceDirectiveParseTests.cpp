#include "Core/State/CoreState.h"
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

struct Fixture {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	ScriptProgram list;

	Fixture()
	{
		env.pools[L"poolfoo"].name = L"PoolFoo";
		env.pools[L"poolbar"].name = L"PoolBar";
		env.resources[L"resourcefoo"].name = L"ResourceFoo";
		env.resources[L"resourcebar"].name = L"ResourceBar";
		env.filters[L"filterone"].name = L"One";
		env.filters[L"filtertwo"].name = L"Two";
		state.config.user_config = L"user";
	}

	bool Copy(const std::wstring &key, const std::wstring &value)
	{
		return ParseResourceCopyTargetDirective(section, key.c_str(), value, &ini_namespace, list, env, factory);
	}

	bool Filter(const std::wstring &key, const std::wstring &value)
	{
		return ParseResourceFilterTargetDirective(section, key.c_str(), value, &ini_namespace, list, env, factory);
	}

	// Which parser built the command, one count per kind.
	size_t Built() const
	{
		return factory.copies.size() + factory.pool_copies.size() + factory.pool_variable_operations.size()
				+ factory.pool_bindings.size() + factory.filter_copies.size() + factory.slot_filters.size()
				+ factory.slot_ranges.size() + factory.pool_ranges.size() + factory.layout_elements.size();
	}
};

}

static void TestLayoutElementDestination()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"vb0->elementformat(position, 0)", L"R32_FLOAT"));
	EXPECT_EQ(f.factory.layout_elements.size(), 1u);
	EXPECT_EQ(f.Built(), 1u);
	EXPECT_EQ(f.list.commands.size(), 1u);
	EXPECT_TRUE(f.list.commands[0]->ini_line == L"[CommandListTest] vb0->elementformat(position, 0) = R32_FLOAT");

	EXPECT_TRUE(f.Copy(L"vb0->elementoffset(position, 0)", L"8"));
	EXPECT_EQ(f.factory.layout_elements.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestInvalidLayoutValueIsRejectedByItsParser()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"vb0->elementformat(position, 0)", L"NOT_A_FORMAT"));
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.list.commands.empty());
}

static void TestPoolVariableDestinations()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"$poolfoo[$i]", L"1 + 2"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);

	EXPECT_TRUE(f.Copy(L"$poolfoo[*]", L"1.5"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 2u);
	EXPECT_EQ(f.Built(), 2u);
	EXPECT_EQ(f.list.commands.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestPoolVariableRangeRejects()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"$poolfoo[:$b]", L"1"));
	EXPECT_TRUE(!f.Copy(L"$poolfoo[$a:]", L"$x * 2"));
	EXPECT_TRUE(f.list.commands.empty());
	EXPECT_EQ(f.Built(), 0u);
	// Each line reports the bound that did not parse, then what a range may be:
	EXPECT_EQ(f.env.warnings.size(), 4u);
	EXPECT_TRUE(!f.env.warnings[1].monospace);
	EXPECT_TRUE(f.env.warnings[1].message.find(L"is only allowed as") != std::wstring::npos);
	EXPECT_TRUE(f.env.warnings[1].message.find(L"$poolfoo[:$b] = 1") != std::wstring::npos);
	EXPECT_TRUE(f.env.warnings[1].message.find(L"[CommandListTest] @ [mod]") != std::wstring::npos);

	// A single index and [*] still build:
	EXPECT_TRUE(f.Copy(L"$poolfoo[$a]", L"1"));
	EXPECT_TRUE(f.Copy(L"$poolfoo[*]", L"1"));
	EXPECT_EQ(f.Built(), 2u);
	EXPECT_EQ(f.env.warnings.size(), 4u);
}

// The range is read from a pool variable (a source) rather than written to it.
static void TestPoolVariableRangeInExpressionRejects()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"$poolfoo[1]", L"$poolbar[$a:$b]"));
	EXPECT_EQ(f.Built(), 0u);
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.env.warnings[0].message.find(L"is only allowed as") != std::wstring::npos);
	EXPECT_TRUE(f.env.warnings[0].message.find(L"$poolbar[$a:$b]") != std::wstring::npos);
}

static void TestPoolVariableRangeFill()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"$poolfoo[$a:$b]", L"$x * 2"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(f.Built(), 1u);

	const PoolVariableSpec &spec = f.factory.pool_variable_operations[0];
	EXPECT_TRUE(spec.dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(spec.dst.range_start && spec.dst.range_end);
	EXPECT_TRUE(spec.expression != nullptr);
	EXPECT_TRUE(spec.src.pool == nullptr);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestPoolVariableRangeCopy()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"$poolfoo[$a:$b]", L"$poolbar[$c:$d]"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(f.Built(), 1u);

	const PoolVariableSpec &spec = f.factory.pool_variable_operations[0];
	EXPECT_TRUE(spec.expression == nullptr);
	EXPECT_TRUE(spec.dst.pool == &f.env.pools[L"poolfoo"]);
	EXPECT_TRUE(spec.dst.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(spec.src.pool == &f.env.pools[L"poolbar"]);
	EXPECT_TRUE(spec.src.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE_VARIABLE);
	EXPECT_TRUE(spec.src.range_start && spec.src.range_end);

	// Both sides may be one pool, and bounds may be literals:
	EXPECT_TRUE(f.Copy(L"$poolfoo[0:1]", L"$poolfoo[2:3]"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestPoolVariableRangeNamespacedPool()
{
	Fixture f;
	f.env.pools[L"pool\\other\\a"].name = L"A";
	f.env.pools[L"pool\\other\\b"].name = L"B";

	EXPECT_TRUE(f.Copy(L"$pool\\other\\a[$a:$b]", L"$pool\\other\\b[$c:$d]"));
	EXPECT_TRUE(f.Copy(L"$pool\\other\\a[$a:$b]", L"1"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 2u);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].dst.pool == &f.env.pools[L"pool\\other\\a"]);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].src.pool == &f.env.pools[L"pool\\other\\b"]);
	EXPECT_TRUE(f.env.warnings.empty());
}

// A range may be the whole value or the whole fill expression, never a part of a larger one.
static void TestPoolVariableRangeSourceMisuse()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"$poolfoo[$a:$b]", L"$poolbar[$c:$d] * 2"));
	EXPECT_TRUE(!f.Copy(L"$poolfoo[$a:$b]", L"$poolbar[$c:$d] + $poolbar[1]"));
	EXPECT_TRUE(!f.Copy(L"$poolfoo[$a:$b]", L"$poolbar[:$d]"));
	EXPECT_TRUE(!f.Copy(L"$poolfoo[$a:$b]", L"$poolbar[$c:"));
	EXPECT_TRUE(!f.Copy(L"$poolfoo[1]", L"$poolbar[$c:$d]"));
	EXPECT_EQ(f.Built(), 0u);

	size_t explained = 0;
	for (const auto &warning : f.env.warnings)
		explained += warning.message.find(L"is only allowed as") != std::wstring::npos;
	EXPECT_EQ(explained, 4u);
}

// Any other destination would copy the whole pool, so the range source is refused:
static void TestPoolVariableRangeSourceForOtherDestinations()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"poolfoo", L"ref $poolbar[$a:$b]"));
	EXPECT_TRUE(!f.Copy(L"resourcefoo", L"copy $poolbar[$a:$b]"));
	EXPECT_EQ(f.Built(), 0u);
	EXPECT_EQ(f.env.warnings.size(), 2u);
	EXPECT_TRUE(f.env.warnings[0].message.find(L"is only allowed as") != std::wstring::npos);
}

static void TestFullRangeVariableNullIsAPoolReset()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"$poolfoo[*]", L"null"));
	EXPECT_TRUE(f.factory.pool_variable_operations.empty());
	EXPECT_EQ(f.factory.pool_copies.size(), 1u);
	EXPECT_TRUE(f.factory.pool_copies[0].src.spec.type == ResourceCopyTargetType::EMPTY);

	// Only the exact word: anything else is an expression.
	EXPECT_TRUE(f.Copy(L"$poolfoo[*]", L"nullx"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
}

static void TestUnparsableVariableExpressionRejects()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"$poolfoo[$i]", L"bad"));
	EXPECT_TRUE(f.list.commands.empty());
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.env.warnings[0].monospace);
}

static void TestPoolBindingComesBeforeTheCopyParsers()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t5", L"$poolfoo"));
	EXPECT_EQ(f.factory.pool_bindings.size(), 1u);
	EXPECT_TRUE(f.factory.pool_bindings[0].pool == &f.env.pools[L"poolfoo"]);
	EXPECT_EQ(f.Built(), 1u);
}

static void TestNotABindingFallsBackToTheCopy()
{
	Fixture f;

	// The binding parser declined, so the destination must still be whole for the copy parser.
	EXPECT_TRUE(f.Copy(L"ps-t5", L"resourcefoo"));
	EXPECT_TRUE(f.factory.pool_bindings.empty());
	EXPECT_EQ(f.factory.copies.size(), 1u);
	EXPECT_EQ(f.factory.copies[0].dst.spec.slot, 5u);
	EXPECT_TRUE(f.factory.copies[0].src.custom_resource == &f.env.resources[L"resourcefoo"]);
}

static void TestResourceCopies()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"resourcebar", L"copy resourcefoo"));
	EXPECT_TRUE(f.Copy(L"resourcebar", L"null"));
	EXPECT_TRUE(f.Copy(L"ps-t0", L"vb1"));
	EXPECT_EQ(f.factory.copies.size(), 3u);
	EXPECT_EQ(f.Built(), 3u);
	EXPECT_TRUE(f.factory.copies[1].src.spec.type == ResourceCopyTargetType::EMPTY);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestPoolCopies()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolbar", L"ref poolfoo"));
	EXPECT_TRUE(f.Copy(L"poolbar", L"null"));
	EXPECT_EQ(f.factory.pool_copies.size(), 2u);
	EXPECT_TRUE(f.factory.copies.empty());

	// A pool source cannot go to anything but a pool.
	EXPECT_TRUE(!f.Copy(L"resourcefoo", L"ref poolfoo"));
	EXPECT_EQ(f.Built(), 2u);
}

static void TestVariableSourceNeedsAVariableDestination()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"resourcefoo", L"$poolfoo[0]"));
	EXPECT_TRUE(f.list.commands.empty());
}

static void TestSlotFilterDestination()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t[filterone]", L"ref resourcefoo"));
	EXPECT_EQ(f.factory.slot_filters.size(), 1u);
	EXPECT_EQ(f.Built(), 1u);
}

static void TestSlotRangeOnEitherSide()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t[$a:$b]", L"ref poolfoo[$c:$d]"));
	EXPECT_TRUE(f.Copy(L"poolbar[$c:$d]", L"ps-t[$a:$b]"));
	EXPECT_EQ(f.factory.slot_ranges.size(), 2u);
	EXPECT_EQ(f.Built(), 2u);
}

static void TestPoolRangeOnEitherSide()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"poolbar[$a:$b]", L"poolfoo[$c:$d]"));
	EXPECT_EQ(f.factory.pool_ranges.size(), 1u);
	EXPECT_EQ(f.Built(), 1u);
}

static void TestUnknownKeyOrSourceIsRejectedQuietly()
{
	Fixture f;

	EXPECT_TRUE(!f.Copy(L"bogus", L"ps-t0"));
	EXPECT_TRUE(!f.Copy(L"resourcefoo", L"bogus"));
	EXPECT_TRUE(!f.Copy(L"ps-t0", L"copy"));
	EXPECT_TRUE(f.list.commands.empty());
	EXPECT_TRUE(f.env.finalised_commands.empty());
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestCommandGoesToTheGivenListOnly()
{
	Fixture f;
	const ScriptProgram other;

	EXPECT_TRUE(f.Copy(L"resourcefoo", L"ps-t0"));
	EXPECT_EQ(f.list.commands.size(), 1u);
	EXPECT_TRUE(other.commands.empty());
	EXPECT_TRUE(f.list.commands[0]->ini_line == L"[CommandListTest] resourcefoo = ps-t0");
	EXPECT_EQ(f.env.finalised_commands.size(), 1u);
	EXPECT_TRUE(f.env.finalised_commands[0] == f.list.commands[0].get());
}

static void TestFilterDirective()
{
	Fixture f;

	EXPECT_TRUE(f.Filter(L"filterone", L"null"));
	EXPECT_TRUE(f.Filter(L"filterone", L"ref filtertwo"));
	EXPECT_EQ(f.factory.filter_copies.size(), 2u);
	EXPECT_EQ(f.list.commands.size(), 2u);
	EXPECT_TRUE(f.list.commands[1]->ini_line == L"[CommandListTest] filterone = ref filtertwo");
	EXPECT_EQ(f.env.finalised_commands.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestFilterDirectiveRejections()
{
	Fixture f;

	EXPECT_TRUE(!f.Filter(L"bogus", L"null"));
	EXPECT_TRUE(!f.Filter(L"filterone", L"bogus"));
	EXPECT_TRUE(!f.Filter(L"resourcefoo", L"null"));
	EXPECT_TRUE(f.list.commands.empty());
	EXPECT_TRUE(f.env.finalised_commands.empty());
}

int main()
{
	TestLayoutElementDestination();
	TestInvalidLayoutValueIsRejectedByItsParser();
	TestPoolVariableDestinations();
	TestPoolVariableRangeRejects();
	TestPoolVariableRangeInExpressionRejects();
	TestPoolVariableRangeFill();
	TestPoolVariableRangeCopy();
	TestPoolVariableRangeNamespacedPool();
	TestPoolVariableRangeSourceMisuse();
	TestPoolVariableRangeSourceForOtherDestinations();
	TestFullRangeVariableNullIsAPoolReset();
	TestUnparsableVariableExpressionRejects();
	TestPoolBindingComesBeforeTheCopyParsers();
	TestNotABindingFallsBackToTheCopy();
	TestResourceCopies();
	TestPoolCopies();
	TestVariableSourceNeedsAVariableDestination();
	TestSlotFilterDestination();
	TestSlotRangeOnEitherSide();
	TestPoolRangeOnEitherSide();
	TestUnknownKeyOrSourceIsRejectedQuietly();
	TestCommandGoesToTheGivenListOnly();
	TestFilterDirective();
	TestFilterDirectiveRejections();

	return 0;
}
