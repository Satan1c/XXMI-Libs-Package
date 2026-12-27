// Variables in pools keyed by filters: $Pool[Filter.A], $Pool->Match(x) and what is rejected with a warning.
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>
#include <vector>

using namespace xxmi;

static CoreState &state = core_state();

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

// Resolvers are plain functions, so the environment the operands are read from is kept here.
RecordingParseEnvironment *reading_env = nullptr;
std::vector<ParsedResourceTarget> targets_read;

std::shared_ptr<OperandNode> ResolveTargetOperand(const std::wstring &token, const OperandLookupScope &context)
{
	ParsedResourceTarget target;
	if (!ParseResourceTarget(token.c_str(), true, context.ini_namespace, context.scope, true, false, *reading_env, &target))
		return nullptr;

	targets_read.push_back(std::move(target));

	return std::make_shared<ConstantNode>(1.0f);
}

struct Fixture {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	ScriptProgram list;

	Fixture()
	{
		env.pools[L"poolf"].name = L"PoolF";
		env.pools[L"poolr"].name = L"PoolR";
		env.filter_pools.insert(L"poolf");
		env.filters[L"filter.alice.icon"].name = L"Filter.Alice.Icon";
		env.filters[L"filter\\mod\\.local.icon"].name = L"Filter\\mod\\Local.Icon";
		env.filters[L"filter\\other\\.remote.icon"].name = L"Filter\\other\\Remote.Icon";
		env.filters[L"filternokey"].name = L"FilterNoKey";
		env.filters[L"filternokey"].match_key = false;
		env.resources[L"resourcea"].name = L"ResourceA";
		env.operands.add_resolver(OperandStage::Target, ResolveTargetOperand);

		reading_env = &env;
		targets_read.clear();
		state.config.user_config = L"user";
	}

	bool Assign(const std::wstring &key, const std::wstring &value, const std::wstring &name_space = ini_namespace)
	{
		return ParseResourceCopyTargetDirective(section, key.c_str(), value, &name_space, list, env, factory);
	}

	CompoundAssignmentResult AssignCompound(const std::wstring &key, const std::wstring &value)
	{
		return ParseCompoundAssignment(section, key.c_str(), &value, nullptr, &list, &list, &ini_namespace, env, factory);
	}

	bool Read(const std::wstring &text) { return ParseCommandExpression(env, text, &ini_namespace, list.scope) != nullptr; }

	bool Store(const std::wstring &value)
	{
		return ParseStoreCommand(section, L"store", value, &ini_namespace, {nullptr, &list, &list, nullptr}, env, factory);
	}

	bool StoreAsync(const std::wstring &value)
	{
		return ParseStoreAsyncCommand(section, L"store_async", value, &ini_namespace, {nullptr, &list, &list, nullptr}, env, factory);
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

void ExpectRejectedWrite(const wchar_t *key, const wchar_t *reason, const wchar_t *instead)
{
	Fixture f;

	EXPECT_FALSE(f.Assign(key, L"40"));
	EXPECT_TRUE(f.Warned(reason));
	EXPECT_TRUE(f.Warned(instead));
	EXPECT_TRUE(f.Warned(L"PoolF"));
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.list.commands.empty());
}

void ExpectRejectedSource(const wchar_t *key, const wchar_t *value, const wchar_t *advice)
{
	Fixture f;

	EXPECT_FALSE(f.Assign(key, value));
	EXPECT_TRUE(f.Warned(advice));
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.list.commands.empty());
}

void ExpectReadsVariable(Fixture &f, const std::wstring &name, const float value)
{
	const std::unique_ptr<Expression> expression = ParseCommandExpression(f.env, name, &ini_namespace, f.list.scope);

	EXPECT_TRUE(expression != nullptr);
	EXPECT_EQ(EvaluateParsed(*expression), value);
	EXPECT_TRUE(targets_read.empty());
	EXPECT_TRUE(f.env.warnings.empty());
}

}

static void TestWrite()
{
	Fixture f;

	EXPECT_TRUE(f.Assign(L"$poolf[filter.alice.icon]", L"$x + 38"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);

	const PoolVariableSpec &spec = f.factory.pool_variable_operations[0];
	EXPECT_TRUE(spec.dst.spec.type == ResourceCopyTargetType::VARIABLE);
	EXPECT_TRUE(spec.dst.pool == &f.env.pools[L"poolf"]);
	EXPECT_TRUE(spec.dst.pool_filter == &f.env.filters[L"filter.alice.icon"]);
	EXPECT_EQ(EvaluateParsed(*spec.expression), 40.0f);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestCompoundWrite()
{
	Fixture f;

	EXPECT_TRUE(f.AssignCompound(L"$poolf[filter.alice.icon] +", L"4") == CompoundAssignmentResult::PARSED);
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(targets_read.size(), 1u);

	const PoolVariableSpec &spec = f.factory.pool_variable_operations[0];
	BackendObject *filter = &f.env.filters[L"filter.alice.icon"];
	EXPECT_TRUE(spec.dst.pool_filter == filter);
	EXPECT_TRUE(targets_read[0].pool_filter == filter);
	EXPECT_EQ(EvaluateParsed(*spec.expression), 5.0f);
	EXPECT_TRUE(f.env.warnings.empty());
}

// Both reads belong to the expression, which runs before the entry is created.
static void TestCompoundWriteOfAMatch()
{
	Fixture f;

	EXPECT_TRUE(f.AssignCompound(L"$poolf[filter.alice.icon] +", L"$poolf->match(ps-t0)") == CompoundAssignmentResult::PARSED);
	EXPECT_EQ(targets_read.size(), 2u);
	EXPECT_TRUE(targets_read[0].pool_filter == &f.env.filters[L"filter.alice.icon"]);
	EXPECT_TRUE(targets_read[1].spec.pool_match);
	EXPECT_EQ(EvaluateParsed(*f.factory.pool_variable_operations[0].expression), 2.0f);
}

static void TestNullStoresTheDefault()
{
	Fixture f;

	EXPECT_TRUE(f.Assign(L"$poolf[filter.alice.icon]", L"null"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].dst.pool_filter == &f.env.filters[L"filter.alice.icon"]);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].expression == nullptr);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestNamespacedFilters()
{
	Fixture f;

	EXPECT_TRUE(f.Assign(L"$poolf[filter.local.icon]", L"1"));
	EXPECT_TRUE(f.Assign(L"$poolf[filter\\other\\.remote.icon]", L"2"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 2u);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].dst.pool_filter == &f.env.filters[L"filter\\mod\\.local.icon"]);
	EXPECT_TRUE(f.factory.pool_variable_operations[1].dst.pool_filter == &f.env.filters[L"filter\\other\\.remote.icon"]);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestDirectRead()
{
	Fixture f;

	EXPECT_TRUE(f.Read(L"$poolf[filter.alice.icon] == 40 && $x"));
	EXPECT_EQ(targets_read.size(), 1u);
	EXPECT_TRUE(targets_read[0].spec.type == ResourceCopyTargetType::VARIABLE);
	EXPECT_TRUE(targets_read[0].spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE);
	EXPECT_TRUE(targets_read[0].pool_filter == &f.env.filters[L"filter.alice.icon"]);
	EXPECT_FALSE(targets_read[0].spec.pool_match);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMatchRead()
{
	Fixture f;

	EXPECT_TRUE(f.Read(L"$poolf->match(ps-t0) + 1"));
	EXPECT_TRUE(f.Read(L"$poolf->match(resourcea)"));
	EXPECT_EQ(targets_read.size(), 2u);

	for (const ParsedResourceTarget &target : targets_read) {
		EXPECT_TRUE(target.spec.type == ResourceCopyTargetType::VARIABLE);
		EXPECT_TRUE(target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::VARIABLE);
		EXPECT_TRUE(target.spec.pool_match);
		EXPECT_TRUE(target.pool == &f.env.pools[L"poolf"]);
		EXPECT_TRUE(target.member_args[0].resource != nullptr);
	}

	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMatchTakesANestedMatch()
{
	Fixture f;

	EXPECT_TRUE(f.Read(L"$poolf->match(poolf->match(ps-t0))"));
	EXPECT_EQ(targets_read.size(), 1u);

	const ParsedResourceTarget &inner = *targets_read[0].member_args[0].resource;
	EXPECT_TRUE(targets_read[0].spec.type == ResourceCopyTargetType::VARIABLE);
	EXPECT_TRUE(inner.spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(inner.spec.pool_match);
}

static void TestResourceMatchConditionIsUnchanged()
{
	Fixture f;

	EXPECT_TRUE(f.Read(L"poolf->match(ps-t0)"));
	EXPECT_EQ(targets_read.size(), 1u);
	EXPECT_TRUE(targets_read[0].spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE);
	EXPECT_TRUE(targets_read[0].spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE);
	EXPECT_TRUE(targets_read[0].spec.pool_match);
}

static void TestAssignOneEntryToAnother()
{
	Fixture f;

	EXPECT_TRUE(f.Assign(L"$poolf[filter.alice.icon]", L"$poolf[filter.local.icon] + $poolf->match(ps-t0)"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_EQ(targets_read.size(), 2u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestStoreCommandTakesAnEntry()
{
	Fixture f;

	EXPECT_TRUE(f.Store(L"$poolf[filter.alice.icon], resourcea, 0"));
	EXPECT_EQ(f.factory.stores.size(), 1u);
	EXPECT_TRUE(f.factory.stores[0].pool_variable->pool_filter == &f.env.filters[L"filter.alice.icon"]);
}

// The first argument is what the command writes to; a match can only be read.
static void TestStoreCommandReadsAMatch()
{
	Fixture f;

	EXPECT_TRUE(f.Store(L"$poolf[filter.alice.icon], resourcea, $poolf->match(ps-t0) + 1"));
	EXPECT_EQ(targets_read.size(), 1u);
	EXPECT_TRUE(targets_read[0].spec.pool_match);
	EXPECT_TRUE(f.env.warnings.empty());

	EXPECT_FALSE(f.Store(L"$poolf->match(ps-t0), resourcea, 0"));
	EXPECT_TRUE(f.Warned(L"Cannot assign to $PoolF->Match(x): store with $PoolF[Filter.Name] = value"));
	EXPECT_EQ(f.factory.stores.size(), 1u);
}

static void TestStoreAsyncTakesAnEntryButNoMatch()
{
	Fixture f;

	EXPECT_TRUE(f.StoreAsync(L"$poolf[filter.alice.icon], resourcea, 0"));
	EXPECT_EQ(f.factory.async_stores.size(), 1u);
	EXPECT_TRUE(f.factory.async_stores[0].pool_variable->pool_filter == &f.env.filters[L"filter.alice.icon"]);
	EXPECT_TRUE(f.env.warnings.empty());

	EXPECT_FALSE(f.StoreAsync(L"$poolf->match(ps-t0), resourcea, 0"));
	EXPECT_TRUE(f.Warned(L"Cannot assign to $PoolF->Match(x): store with $PoolF[Filter.Name] = value"));
	EXPECT_EQ(f.factory.async_stores.size(), 1u);
}

static void TestStoreCommandsRejectAFilterPoolRange()
{
	Fixture f;

	EXPECT_FALSE(f.Store(L"$poolf[0:2], resourcea, 0"));
	EXPECT_FALSE(f.StoreAsync(L"$poolf[0:2], resourcea, 0"));
	EXPECT_TRUE(f.Warned(L"no index range"));
	EXPECT_TRUE(f.factory.stores.empty());
	EXPECT_TRUE(f.factory.async_stores.empty());
}

static void TestRejectedWrites()
{
	ExpectRejectedWrite(L"$poolf->match(ps-t0)", L"Cannot assign to $PoolF->Match(x)", L"$PoolF[Filter.Name] = value");
	ExpectRejectedWrite(L"$poolf[*]", L"no index range", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[0:2]", L"no index range", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[]", L"no index range", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[0]", L"0 is not one", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[$i]", L"$i is not one", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[filter.bob.icon]", L"filter.bob.icon is not one", L"$PoolF[Filter.Name]");
	ExpectRejectedWrite(L"$poolf[filternokey]", L"FilterNoKey cannot be a key", L"needs match_hash or match_dhash");
}

static void ExpectRejectedCompound(const wchar_t *key, const wchar_t *reason, const wchar_t *instead)
{
	Fixture f;

	EXPECT_TRUE(f.AssignCompound(key, L"1") == CompoundAssignmentResult::INVALID);
	EXPECT_TRUE(f.Warned(reason));
	EXPECT_TRUE(f.Warned(instead));
	EXPECT_EQ(f.env.warnings.size(), 1u);
	EXPECT_TRUE(f.list.commands.empty());
}

static void TestRejectedCompoundWrites()
{
	ExpectRejectedCompound(L"$poolf->match(ps-t0) +", L"Cannot assign to $PoolF->Match(x)", L"$PoolF[Filter.Name] = value");
	ExpectRejectedCompound(L"$poolf[*] +", L"no index range", L"$PoolF[Filter.Name]");
	ExpectRejectedCompound(L"$poolf[0:2] +", L"no index range", L"$PoolF[Filter.Name]");
	ExpectRejectedCompound(L"$poolf[0] +", L"0 is not one", L"$PoolF[Filter.Name]");
	ExpectRejectedCompound(L"$poolr[filter.alice.icon] +", L"add pool_index_type = filter to [PoolR]", L"PoolR[filter.alice.icon]");
}

static void TestRejectedRangeCopies()
{
	ExpectRejectedSource(L"$poolr[0:2]", L"$poolf[0:2]", L"Filter pool PoolF has no index range");
	ExpectRejectedSource(L"$poolf[0:2]", L"$poolr[0:2]", L"Filter pool PoolF has no index range");
}

static void TestRejectedBinding()
{
	ExpectRejectedSource(L"ps-t1", L"$poolf", L"Filter pool PoolF has no value of its own");

	Fixture f;
	EXPECT_TRUE(f.Assign(L"ps-t1", L"$poolr"));
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestRejectedReads()
{
	Fixture f;

	EXPECT_FALSE(f.Read(L"$poolf[filter.bob.icon]"));
	EXPECT_TRUE(f.Warned(L"filter.bob.icon is not one: write $PoolF[Filter.Name]"));

	EXPECT_FALSE(f.Read(L"$poolf[0:2]"));
	EXPECT_TRUE(f.Warned(L"no index range"));
	EXPECT_TRUE(targets_read.empty());
}

static void TestBarePoolIsNoValue()
{
	Fixture f;

	EXPECT_FALSE(f.Read(L"$poolf"));
	EXPECT_TRUE(f.Warned(L"Filter pool PoolF has no value of its own: read $PoolF[Filter.Name] or $PoolF->Match(x)"));

	EXPECT_FALSE(f.Assign(L"$poolf[filter.alice.icon]", L"$poolf"));
	EXPECT_TRUE(f.list.commands.empty());
	EXPECT_TRUE(targets_read.empty());
}

static void TestDeclaredVariableWithThePoolName()
{
	Fixture f;
	VariableScope scope(1);
	ScriptVariable local(L"$poolf", 8, VariableFlags::NONE);

	RegisterCoreOperands(f.env.operands);
	f.list.scope = &scope;

	command_list_globals.try_emplace(L"$poolf", L"$poolf", 7, VariableFlags::GLOBAL);
	ExpectReadsVariable(f, L"$poolf", 7.0f);

	command_list_globals.clear();
	scope.front()[L"$poolf"] = &local;
	ExpectReadsVariable(f, L"$poolf", 8.0f);

	scope.front().clear();
	EXPECT_FALSE(f.Read(L"$poolf"));
	EXPECT_TRUE(f.Warned(L"Filter pool PoolF has no value of its own"));
}

static void TestIdentityAndSizeReadsStay()
{
	Fixture f;

	EXPECT_TRUE(f.Read(L"@poolf"));
	EXPECT_TRUE(f.Read(L"#poolf"));
	EXPECT_TRUE(f.Read(L"$poolf->size"));
	EXPECT_TRUE(f.Read(L"$poolr"));
	EXPECT_EQ(targets_read.size(), 4u);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestResourcesDoNotTakeThePoolOrAVariable()
{
	const wchar_t *const assign_a_match = L"cannot take filter pool PoolF or its variables: assign PoolF->Match(x)";

	ExpectRejectedSource(L"ps-t1", L"$poolf->match(ps-t0)", assign_a_match);
	ExpectRejectedSource(L"ps-t1", L"$poolf[filter.alice.icon]", assign_a_match);
	ExpectRejectedSource(L"ps-t1", L"poolf", assign_a_match);
	ExpectRejectedSource(L"resourcea", L"ref $poolf->match(ps-t0)", assign_a_match);
	ExpectRejectedSource(L"ps-t[0:1]", L"$poolf->match(ps-t0)", assign_a_match);
	ExpectRejectedSource(L"ps-t1", L"$poolf", L"or PoolF->Match(x) for a resource");
	ExpectRejectedSource(L"ps-t1", L"ref $poolf", L"or PoolF->Match(x) for a resource");
	ExpectRejectedSource(L"resourcea", L"$poolf", L"or PoolF->Match(x) for a resource");
}

static void TestWholePoolTakesOnlyNull()
{
	const wchar_t *const name_an_entry = L"store with $PoolF[Filter.Name] = value or PoolF[Filter.Name] = ref Resource.Name";

	ExpectRejectedSource(L"$poolf", L"1", name_an_entry);
	ExpectRejectedSource(L"$poolf", L"$x + 1", name_an_entry);

	Fixture f;
	EXPECT_TRUE(f.Assign(L"$poolf", L"null"));
	EXPECT_EQ(f.factory.pool_copies.size(), 1u);
	EXPECT_FALSE(f.Assign(L"$poolf", L"3", L"user"));
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestFilterKeyOnOtherPoolsMakesNoCommand()
{
	ExpectRejectedSource(L"$poolr[filter.alice.icon]", L"40", L"add pool_index_type = filter to [PoolR]");
}

static void TestOtherPoolTypes()
{
	Fixture f;

	EXPECT_FALSE(f.Read(L"$poolr->match(ps-t0)"));
	EXPECT_TRUE(f.Warned(L"add pool_index_type = filter to [PoolR] to use PoolR->Match(x)"));

	EXPECT_FALSE(f.Read(L"$poolr[filter.alice.icon]"));
	EXPECT_TRUE(f.Warned(L"to use PoolR[filter.alice.icon]"));

	EXPECT_TRUE(f.Read(L"$poolr[$i]"));
	EXPECT_TRUE(f.Assign(L"$poolr[$i]", L"1"));
	EXPECT_EQ(f.factory.pool_variable_operations.size(), 1u);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].dst.pool_filter == nullptr);
	EXPECT_TRUE(f.factory.pool_variable_operations[0].dst.pool_dynamic_index != nullptr);
}

// The parser of a resource stored under a filter must not take a variable, and the other way round.
static void TestKindsDoNotMix()
{
	Fixture f;

	EXPECT_FALSE(f.Assign(L"poolf[filter.alice.icon]", L"$poolf[filter.local.icon]"));
	EXPECT_TRUE(f.Warned(L"stores a custom resource"));

	EXPECT_FALSE(f.Assign(L"$poolf[filter.alice.icon]", L"ref resourcea"));
	EXPECT_TRUE(f.factory.filter_pool_stores.empty());
	EXPECT_TRUE(f.factory.pool_variable_operations.empty());
}

// The pool cannot persist variables, so a value left in the user config is unknown there.
static void TestUserConfigValueIsUnknown()
{
	Fixture f;
	unknown_variables.clear();

	EXPECT_FALSE(f.Assign(L"$poolf[0]", L"3", L"user"));
	EXPECT_TRUE(f.factory.pool_variable_operations.empty());
	EXPECT_EQ(unknown_variables[L"$poolf[0]"], 3.0f);
}

// The first load can run before the user config is known, and the root ini has no namespace either.
static void TestRootIniIsNotAnUnknownUserConfig()
{
	Fixture f;
	state.config.user_config.clear();
	unknown_variables.clear();

	EXPECT_FALSE(f.Assign(L"$poolf", L"40", L""));
	EXPECT_TRUE(f.Warned(L"PoolF"));
	EXPECT_TRUE(f.factory.pool_variable_operations.empty());
	EXPECT_TRUE(unknown_variables.empty());
}

int main()
{
	TestWrite();
	TestCompoundWrite();
	TestCompoundWriteOfAMatch();
	TestNullStoresTheDefault();
	TestNamespacedFilters();
	TestDirectRead();
	TestMatchRead();
	TestMatchTakesANestedMatch();
	TestResourceMatchConditionIsUnchanged();
	TestAssignOneEntryToAnother();
	TestStoreCommandTakesAnEntry();
	TestStoreCommandReadsAMatch();
	TestStoreAsyncTakesAnEntryButNoMatch();
	TestStoreCommandsRejectAFilterPoolRange();
	TestRejectedWrites();
	TestRejectedCompoundWrites();
	TestRejectedRangeCopies();
	TestRejectedBinding();
	TestRejectedReads();
	TestBarePoolIsNoValue();
	TestDeclaredVariableWithThePoolName();
	TestIdentityAndSizeReadsStay();
	TestResourcesDoNotTakeThePoolOrAVariable();
	TestWholePoolTakesOnlyNull();
	TestFilterKeyOnOtherPoolsMakesNoCommand();
	TestOtherPoolTypes();
	TestKindsDoNotMix();
	TestUserConfigValueIsUnknown();
	TestRootIniIsNotAnUnknownUserConfig();
	return 0;
}
