// src-ps-t0 and the other slots as the game bound them: accepted forms, rejected forms and the usage flag.
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "Script/Commands/TargetParse.h"
#include "Script/Expressions/ExpressionParser.h"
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
	ScriptProgram list, post;

	Fixture()
	{
		env.pools[L"poolfoo"].name = L"PoolFoo";
		env.pools[L"poolf"].name = L"PoolF";
		env.filter_pools.insert(L"poolf");
		env.filters[L"filtera"].name = L"FilterA";
		env.filters[L"filterb"].name = L"FilterB";
		env.resources[L"resourcefoo"].name = L"ResourceFoo";
		state.config.user_config = L"user";
		state.config.game_bindings_used = false;
	}

	bool Parse(const std::wstring &text, ParsedResourceTarget *out, const bool is_source = true, const bool allow_range = false)
	{
		return ParseResourceTarget(text.c_str(), is_source, &ini_namespace, nullptr, true, allow_range, env, out);
	}

	bool Copy(const std::wstring &key, const std::wstring &value)
	{
		return ParseResourceCopyTargetDirective(section, key.c_str(), value, &ini_namespace, list, env, factory);
	}

	CommandListTargets Lists()
	{
		return {nullptr, nullptr, &list, &post};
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

RecordingParseEnvironment *expression_environment = nullptr;

// Stands for the real target operand, which the D3D11 backend registers: 5 for a game binding, 1 for any other target.
std::shared_ptr<OperandNode> ResolveTargetOperand(const std::wstring &token, const OperandLookupScope &)
{
	ParsedResourceTarget target;
	if (!ParseResourceTarget(token.c_str(), true, &ini_namespace, nullptr, true, false, *expression_environment, &target))
		return nullptr;

	return std::make_shared<ConstantNode>(target.spec.game_binding ? 5.0f : 1.0f);
}

float ValueOf(Fixture &f, const std::wstring &expression)
{
	const OperandLookupScope context{.ini_namespace = &ini_namespace, .scope = nullptr};
	const ExpressionParseResult result = ParseExpression(expression, f.env.operands, context);

	EXPECT_TRUE(result.node != nullptr);
	return result.node->evaluate(nullptr);
}

SlotKey KeyOf(Fixture &f, const std::wstring &text)
{
	ParsedResourceTarget target;
	EXPECT_TRUE(f.Parse(text, &target));

	return SlotKey(target.spec);
}

}

static void TestEverySlotIsAccepted()
{
	struct Case {
		const wchar_t *text;
		ResourceCopyTargetType type;
		wchar_t shader_type;
		unsigned slot;
	};

	const Case cases[] = {
		{L"src-vs-t0", ResourceCopyTargetType::SHADER_RESOURCE, L'v', 0},
		{L"src-hs-t1", ResourceCopyTargetType::SHADER_RESOURCE, L'h', 1},
		{L"src-ds-t2", ResourceCopyTargetType::SHADER_RESOURCE, L'd', 2},
		{L"src-gs-t3", ResourceCopyTargetType::SHADER_RESOURCE, L'g', 3},
		{L"src-ps-t127", ResourceCopyTargetType::SHADER_RESOURCE, L'p', 127},
		{L"src-cs-t5", ResourceCopyTargetType::SHADER_RESOURCE, L'c', 5},
		{L"src-vs-cb0", ResourceCopyTargetType::CONSTANT_BUFFER, L'v', 0},
		{L"src-hs-cb1", ResourceCopyTargetType::CONSTANT_BUFFER, L'h', 1},
		{L"src-ds-cb2", ResourceCopyTargetType::CONSTANT_BUFFER, L'd', 2},
		{L"src-gs-cb3", ResourceCopyTargetType::CONSTANT_BUFFER, L'g', 3},
		{L"src-ps-cb13", ResourceCopyTargetType::CONSTANT_BUFFER, L'p', 13},
		{L"src-cs-cb5", ResourceCopyTargetType::CONSTANT_BUFFER, L'c', 5},
		{L"src-vb31", ResourceCopyTargetType::VERTEX_BUFFER, L'\0', 31},
		{L"src-ib", ResourceCopyTargetType::INDEX_BUFFER, L'\0', 0},
	};

	for (const Case &expected : cases) {
		Fixture f;
		ParsedResourceTarget target;

		EXPECT_TRUE(f.Parse(expected.text, &target));
		EXPECT_TRUE(target.spec.game_binding);
		EXPECT_TRUE(target.spec.type == expected.type);
		EXPECT_TRUE(target.spec.shader_type == expected.shader_type);
		EXPECT_EQ(target.spec.slot, expected.slot);
		EXPECT_TRUE(f.env.warnings.empty());
		EXPECT_TRUE(state.config.game_bindings_used);
	}
}

static void TestPlainSlotsStayPlain()
{
	Fixture f;
	ParsedResourceTarget target;

	EXPECT_TRUE(f.Parse(L"ps-t0", &target));
	EXPECT_FALSE(target.spec.game_binding);
	EXPECT_FALSE(state.config.game_bindings_used);
}

static void TestDynamicIndex()
{
	for (const wchar_t *text : { L"src-ps-t[$i]", L"src-vs-cb[$i + 1]", L"src-vb[$i]" }) {
		Fixture f;
		ParsedResourceTarget target;

		EXPECT_TRUE(f.Parse(text, &target));
		EXPECT_TRUE(target.spec.game_binding);
		EXPECT_TRUE(target.slot_expression != nullptr);
		EXPECT_TRUE(f.env.warnings.empty());
	}
}

static void TestSlotRange()
{
	Fixture f;
	ParsedResourceTarget range;
	ParsedResourceTarget refused;

	EXPECT_TRUE(f.Parse(L"src-ps-t[$a:$b]", &range, true, true));
	EXPECT_TRUE(range.spec.game_binding);
	EXPECT_TRUE(range.spec.IsRange());
	EXPECT_TRUE(f.env.warnings.empty());

	EXPECT_FALSE(f.Parse(L"src-ps-t[$a:$b]", &refused));
}

static void TestFilterPicksOneSlot()
{
	Fixture f;
	ParsedResourceTarget slot;
	ParsedResourceTarget width;

	EXPECT_TRUE(f.Parse(L"src-ps-t[filtera]", &slot));
	EXPECT_TRUE(slot.spec.game_binding);
	EXPECT_TRUE(slot.slot_filter == &f.env.filters[L"filtera"]);
	EXPECT_TRUE(slot.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE);

	EXPECT_TRUE(f.Parse(L"src-ps-t[filtera]->width", &width));
	EXPECT_TRUE(width.slot_filter == &f.env.filters[L"filtera"]);
	EXPECT_TRUE(width.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_WIDTH);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMembers()
{
	Fixture f;
	ParsedResourceTarget size;
	ParsedResourceTarget region;

	EXPECT_TRUE(f.Parse(L"src-vb0->size", &size));
	EXPECT_TRUE(size.spec.game_binding);
	EXPECT_TRUE(size.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_SIZE);

	EXPECT_TRUE(f.Parse(L"src-ps-cb0->region(16, 32)", &region));
	EXPECT_TRUE(region.spec.game_binding);
	EXPECT_TRUE(region.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_REGION);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMatchChecksTheSlot()
{
	for (const wchar_t *slot : { L"src-ps-t0", L"src-ps-t[$i]", L"src-vs-cb1", L"src-vb0", L"src-ib" }) {
		Fixture f;
		ParsedResourceTarget target;

		EXPECT_TRUE(f.Parse(std::wstring(slot) + L"->match(filtera & ~filterb | cafe86c8)", &target));
		EXPECT_TRUE(target.spec.game_binding);
		EXPECT_TRUE(target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::RESOURCE_MATCH);
		EXPECT_EQ(target.member_args[0].match->filters.size(), 2u);
		EXPECT_TRUE(f.env.warnings.empty());
	}
}

static void TestMatchTakesTheSlot()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"resourcefoo", L"ref src-ps-t0->match(filtera)"));
	EXPECT_EQ(f.factory.copies.size(), 1u);

	const ParsedResourceTarget &src = f.factory.copies[0].src;
	EXPECT_TRUE(src.spec.IsGameBindingMatch());
	EXPECT_TRUE(src.member_args[0].match != nullptr);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestMatchedSlotNeedsOneDestination()
{
	for (const wchar_t *destination : { L"ps-t[filtera]", L"ps-t[0:2]", L"poolfoo[0:2]" }) {
		Fixture f;

		EXPECT_FALSE(f.Copy(destination, L"ref src-ps-t0->match(filterb)"));
		EXPECT_TRUE(f.Warned(L"src-<slot>->Match(x) cannot be assigned to a slot filter or a range"));
	}
}

static void TestPoolMatchComparesTheGameBinding()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t0", L"poolf->match(src-ps-t0)"));
	EXPECT_EQ(f.factory.copies.size(), 1u);

	const ParsedResourceTarget &src = f.factory.copies[0].src;
	EXPECT_TRUE(src.spec.pool_match);
	EXPECT_FALSE(src.spec.game_binding);
	EXPECT_TRUE(src.member_args[0].resource->spec.game_binding);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestSourceOfEveryCommand()
{
	Fixture f;

	EXPECT_TRUE(f.Copy(L"ps-t0", L"ref src-ps-t0"));
	EXPECT_TRUE(f.Copy(L"resourcefoo", L"copy src-vb0"));
	EXPECT_TRUE(f.Copy(L"ps-t[filtera]", L"ref src-ps-t[$i]"));
	EXPECT_TRUE(f.Copy(L"poolfoo[0:2]", L"ref src-ps-t[0:2]"));
	EXPECT_TRUE(f.factory.copies[0].src.spec.game_binding);
	EXPECT_FALSE(f.factory.copies[0].dst.spec.game_binding);
	EXPECT_TRUE(f.factory.copies[1].src.spec.game_binding);
	EXPECT_TRUE(f.factory.slot_filters[0].src.spec.game_binding);
	EXPECT_TRUE(f.factory.pool_ranges.size() + f.factory.slot_ranges.size() == 1u);

	EXPECT_TRUE(ParseCheckTextureOverrideCommand(section, L"checktextureoverride", L"src-ps-t[$a:$b]", &ini_namespace,
			f.Lists(), f.env, f.factory));
	EXPECT_TRUE(f.factory.texture_override_checks[0].target.spec.game_binding);

	EXPECT_TRUE(ParseFrameAnalysisDumpCommand(section, L"dump", L"dump_tex src-ps-t0", &ini_namespace,
			f.Lists(), f.env, f.factory));
	EXPECT_TRUE(f.factory.analysis_dumps[0].target.spec.game_binding);

	command_list_globals.insert({L"$result", ScriptVariable(L"$result", 0.0f, VariableFlags::NONE)});
	EXPECT_TRUE(ParseStoreCommand(section, L"store", L"$result, src-vs-cb0, 4", &ini_namespace, f.Lists(), f.env, f.factory));
	EXPECT_TRUE(f.factory.stores[0].source.spec.game_binding);

	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestExpressions()
{
	Fixture f;
	expression_environment = &f.env;
	f.env.operands.add_resolver(OperandStage::Target, ResolveTargetOperand);

	EXPECT_EQ(ValueOf(f, L"src-ps-t0"), 5.0f);
	EXPECT_EQ(ValueOf(f, L"src-ps-t0->match(filtera)"), 5.0f);
	EXPECT_EQ(ValueOf(f, L"$x + src-vb0->size"), 7.0f);
	EXPECT_EQ(ValueOf(f, L"$x - src-ib"), -3.0f);
	EXPECT_EQ(ValueOf(f, L"src-ps-t[$i] == ps-t0"), 0.0f);
	EXPECT_TRUE(f.env.warnings.empty());
}

static void TestVariableNamedSrcStillSubtracts()
{
	Fixture f;
	ParsedResourceTarget target;

	f.Parse(L"$src-1", &target);
	EXPECT_FALSE(f.Warned(L"game binding"));
	EXPECT_FALSE(state.config.game_bindings_used);
}

static void TestOtherTargetsAreRejected()
{
	const wchar_t *rejected[] = {
		L"src-o0", L"src-od", L"src-ps-u0", L"src-cs-u1", L"src-so0", L"src-this", L"src-resourcefoo", L"src-poolfoo[0]",
		L"src-null", L"src-bb", L"src-ps-t128", L"src-ps-cb15", L"src-vb32", L"src-ps", L"src-", L"src-src-ps-t0",
	};

	for (const wchar_t *text : rejected) {
		Fixture f;
		ParsedResourceTarget target;

		EXPECT_FALSE(f.Parse(text, &target));
		EXPECT_FALSE(target.spec.game_binding);
		EXPECT_TRUE(f.Warned(text));
		EXPECT_TRUE(f.Warned(L"is not a game binding"));
		EXPECT_FALSE(state.config.game_bindings_used);
	}
}

static void TestDestinationsAreRejected()
{
	for (const wchar_t *text : { L"src-ps-t0", L"src-vb0", L"src-ps-t[$i]", L"src-ps-t[filtera]", L"src-ps-t[0:2]" }) {
		Fixture f;

		EXPECT_FALSE(f.Copy(text, L"ref resourcefoo"));
		EXPECT_TRUE(f.Warned(L"is read-only: assign to "));
		EXPECT_TRUE(f.list.commands.empty());
		EXPECT_FALSE(state.config.game_bindings_used);
	}
}

static void TestClearIsRejected()
{
	Fixture f;

	EXPECT_FALSE(ParseClearViewCommand(section, L"clear", L"src-ps-t0", &ini_namespace, f.Lists(), f.env, f.factory));
	EXPECT_TRUE(f.Warned(L"Cannot clear src-ps-t0: it is read-only"));
	EXPECT_TRUE(f.factory.clears.empty());
}

static void TestKeysTellTheTwoBindingsApart()
{
	Fixture f;

	EXPECT_FALSE(KeyOf(f, L"ps-t0") == KeyOf(f, L"src-ps-t0"));
	EXPECT_TRUE(KeyOf(f, L"src-ps-t0") == KeyOf(f, L"src-ps-t0"));
	EXPECT_FALSE(KeyOf(f, L"src-ps-t0") == KeyOf(f, L"src-ps-t1"));
	EXPECT_FALSE(KeyOf(f, L"src-ps-t0") == KeyOf(f, L"src-vs-t0"));
	EXPECT_FALSE(KeyOf(f, L"src-ps-t0") == KeyOf(f, L"src-ps-cb0"));
}

static void TestModBindReplacesOnlyThePlainSlot()
{
	Fixture f;
	const ResourceCopyTargetType srv = ResourceCopyTargetType::SHADER_RESOURCE;

	EXPECT_TRUE(KeyOf(f, L"ps-t0").IsReplacedByBind(srv, L'p', 0));
	EXPECT_FALSE(KeyOf(f, L"src-ps-t0").IsReplacedByBind(srv, L'p', 0));
	EXPECT_FALSE(KeyOf(f, L"ps-t1").IsReplacedByBind(srv, L'p', 0));
	EXPECT_FALSE(KeyOf(f, L"vs-t0").IsReplacedByBind(srv, L'p', 0));
}

int main()
{
	TestEverySlotIsAccepted();
	TestPlainSlotsStayPlain();
	TestDynamicIndex();
	TestSlotRange();
	TestFilterPicksOneSlot();
	TestMembers();

	TestMatchChecksTheSlot();
	TestMatchTakesTheSlot();
	TestMatchedSlotNeedsOneDestination();
	TestPoolMatchComparesTheGameBinding();

	TestSourceOfEveryCommand();
	TestExpressions();
	TestVariableNamedSrcStillSubtracts();

	TestOtherTargetsAreRejected();
	TestDestinationsAreRejected();
	TestClearIsRejected();

	TestKeysTellTheTwoBindingsApart();
	TestModBindReplacesOnlyThePlainSlot();
	return 0;
}
