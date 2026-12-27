// `param[a:b] = $PoolFoo[c:d]`: the line, the command it builds, and the lines that are close to it but rejected.
#include "Core/Commands/ResourceCommands.h"
#include "Core/Commands/ScriptCommands.h"
#include "Core/PoolIndex.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/support/RuntimeBackendStubs.h"
#include "tests/test_support.h"

#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

constexpr std::size_t PARAM_COUNT = 64;

constexpr float POOL_DEFAULT = -1.0f;

class RecordingContext final : public ExecutionContext {
public:
	std::vector<std::wstring> lines;
	bool logging = false;

	bool ScriptLogEnabled() const override { return logging; }
	void ScriptLog(const wchar_t *text) override { lines.emplace_back(text); }
};

// Counts up on every read, so a bound that is read twice in one run gives another range.
class CountingNode final : public OperandNode {
public:
	static inline float next = 0;
	static inline int reads = 0;

	float evaluate(ExecutionContext *) override
	{
		++reads;
		return next++;
	}
};

class InvalidReadNode final : public OperandNode {
public:
	float evaluate(ExecutionContext *context) override
	{
		++context->invalid_ini_param_reads;
		return 0;
	}
};

std::shared_ptr<OperandNode> ResolveTestVariable(const std::wstring &token, const OperandLookupScope &)
{
	if (token == L"$counter")
		return std::make_shared<CountingNode>();
	if (token == L"$invalid")
		return std::make_shared<InvalidReadNode>();
	if (token == L"$nan")
		return std::make_shared<ConstantNode>(NAN);

	return nullptr;
}

// The physical slots of a variable pool; an element that was never written reads as the default of the pool.
struct FakePool {
	core::PoolIndex index;
	std::map<std::size_t, ScriptVariable> written;
	ScriptVariable default_value{L"$PoolFoo", POOL_DEFAULT, VariableFlags::NONE};

	void Reset(const core::PoolIndexType type, const std::vector<float> &values)
	{
		index.index_type = type;
		index.Initialize(values.size());
		written.clear();

		for (std::size_t slot = 0; slot < values.size(); ++slot)
			written.emplace(slot, ScriptVariable(L"$PoolFoo", values[slot], VariableFlags::NONE));
	}

	ScriptVariable *Element(const int element)
	{
		const std::size_t slot = index.GetElementIndex(static_cast<float>(element), true, false, {});
		const auto it = written.find(slot);

		return it == written.end() ? &default_value : &it->second;
	}
};

// Wires the parsed line to the fake pool, as the backend wires it to a real one.
class RunnableCommandFactory : public RecordingCommandFactory {
public:
	FakePool pool;
	std::vector<std::wstring> warnings;
	bool analyse = false;

	std::unique_ptr<ScriptCommand> CreateIniParamRangeCopy(IniParamRangeCopySpec &&spec) override
	{
		auto command = std::make_unique<IniParamRangeCopy>();
		const auto src = std::make_shared<ParsedResourceTarget>(std::move(spec.src));

		command->target = std::move(spec.target);
		command->source.resolve = [this, src](ExecutionContext &context, int *first, unsigned *count) {
			const float start = src->range_start->evaluate(context);
			const float end = src->range_end->evaluate(context);

			return core::ResolveRangeBounds(start, end, static_cast<unsigned>(pool.index.GetPoolSize()), true, first, count);
		};
		command->source.element = [this](const int first, const unsigned index) {
			return pool.Element(first + static_cast<int>(index));
		};
		command->warn = [this](const std::wstring &text) { warnings.push_back(text); };
		command->analyse_frame = [this] { return analyse; };
		command->format_value = FormatLogFloat;

		return command;
	}
};

struct Line {
	RecordingParseEnvironment env;
	RunnableCommandFactory factory;
	RecordingContext context;
	ScriptProgram list;
	VariableScope scope;

	Line()
	{
		test::ResetOverrideStubs();
		core_state().config.iniParamsReserved = 0;

		for (std::size_t slot = 0; slot < PARAM_COUNT; ++slot)
			*IniParamSlot(slot) = 100.0f + static_cast<float>(slot);

		scope.emplace_front();
		list.scope = &scope;

		env.pools[L"poolfoo"].name = L"PoolFoo";
		env.operands.add_resolver(OperandStage::Variable, ResolveTestVariable);
		factory.pool.Reset(core::PoolIndexType::RING, {10, 11, 12, 13, 14, 15, 16, 17});
	}

	bool Assign(const std::wstring &key, const std::wstring &value)
	{
		return ParseIniParamOverride(section, key.c_str(), &value, &list, &ini_namespace, env, factory);
	}

	CompoundAssignmentResult Compound(const std::wstring &target, const std::wstring &op, const std::wstring &value)
	{
		const std::wstring key = target + L" " + op;
		const std::wstring raw = key + L"= " + value;

		return ParseCompoundAssignment(section, key.c_str(), &value, &raw, &list, &list, &ini_namespace, env, factory);
	}

	void Run()
	{
		context.update_params = false;
		list.commands.back()->run(context);
	}

	void AssignAndRun(const std::wstring &key, const std::wstring &value)
	{
		EXPECT_TRUE(Assign(key, value));
		EXPECT_TRUE(env.warnings.empty());
		Run();
	}
};

bool Contains(const std::wstring &text, const std::wstring &part)
{
	return text.find(part) != std::wstring::npos;
}

void ExpectParams(const std::size_t first, const std::vector<float> &expected)
{
	for (std::size_t i = 0; i < expected.size(); ++i)
		EXPECT_EQ(*IniParamSlot(first + i), expected[i]);
}

void ExpectNothingWritten(const Line &line)
{
	EXPECT_FALSE(line.context.update_params);

	for (std::size_t slot = 0; slot < PARAM_COUNT; ++slot)
		EXPECT_EQ(*IniParamSlot(slot), 100.0f + static_cast<float>(slot));
}

}

static void TestEachIndexTakesTheElementAtItsPosition()
{
	Line line;

	line.AssignAndRun(L"param[5:8]", L"$poolfoo[2:5]");

	ExpectParams(4, {104, 12, 13, 14, 15, 109});
	EXPECT_TRUE(line.context.update_params);
	EXPECT_TRUE(line.factory.warnings.empty());
	EXPECT_EQ(line.list.commands.size(), 1u);
	EXPECT_TRUE(line.list.commands[0]->ini_line == L"[CommandListTest] param[5:8] = $poolfoo[2:5]");
}

static void TestLiteralTargetBoundsReserveTheirRows()
{
	Line line;

	EXPECT_TRUE(line.Assign(L"param[208:223]", L"$poolfoo[0:15]"));

	EXPECT_EQ(core_state().config.iniParamsReserved, 56);
}

static void TestBoundsMayBeExpressions()
{
	Line line;

	// $a = 1, $b = 2, $c = 3, $d = 4:
	line.AssignAndRun(L"param[$a:$b * 2]", L"$poolfoo[$c:$c + 3]");

	ExpectParams(0, {100, 13, 14, 15, 16, 105});
}

static void TestABoundIsReadOncePerRun()
{
	Line line;
	CountingNode::next = 0;
	CountingNode::reads = 0;

	line.AssignAndRun(L"param[0:2]", L"$poolfoo[$counter:2]");
	EXPECT_EQ(CountingNode::reads, 1);
	ExpectParams(0, {10, 11, 12, 103});

	// The next run reads 1, which leaves two elements for three params:
	line.Run();
	EXPECT_EQ(CountingNode::reads, 2);
	EXPECT_EQ(line.factory.warnings.size(), 1u);

	CountingNode::next = 0;
	CountingNode::reads = 0;
	line.AssignAndRun(L"param[$counter:3]", L"$poolfoo[4:7]");
	EXPECT_EQ(CountingNode::reads, 1);
	ExpectParams(0, {14, 15, 16, 17, 104});
}

static void TestUnequalSizesWriteNothing()
{
	Line line;

	line.AssignAndRun(L"param[0:3]", L"$poolfoo[0:2]");

	ExpectNothingWritten(line);
	EXPECT_EQ(line.factory.warnings.size(), 1u);
	EXPECT_TRUE(line.factory.warnings[0]
			== L"Pool range sizes differ (4 vs 3)\n - [[CommandListTest] param[0:3] = $poolfoo[0:2]]\n");

	// Like a pool to pool copy, it warns on each run:
	line.Run();
	EXPECT_EQ(line.factory.warnings.size(), 2u);
}

static void TestInvalidSourceBoundsWriteNothing()
{
	for (const wchar_t *const source : {L"$poolfoo[3:0]", L"$poolfoo[0:8]", L"$poolfoo[$nan:3]"}) {
		Line line;

		line.AssignAndRun(L"param[0:3]", source);

		ExpectNothingWritten(line);
		// The message of the source comes from its resolver:
		EXPECT_TRUE(line.factory.warnings.empty());
		EXPECT_TRUE(test::OverlayWarnings().empty());
	}
}

static void TestInvalidTargetBoundsWarnOnceAndWriteNothing()
{
	for (const wchar_t *const target : {L"param[$d:$a]", L"param[$a - 2:2]", L"param[61:64]"}) {
		Line line;

		line.AssignAndRun(target, L"$poolfoo[0:3]");
		line.Run();

		ExpectNothingWritten(line);
		EXPECT_TRUE(line.factory.warnings.empty());
		EXPECT_EQ(test::OverlayWarnings().size(), 1u);
		EXPECT_TRUE(Contains(test::OverlayWarnings()[0], L"is out of range or reversed (64 indices available)"));
	}
}

static void TestAnInvalidParamReadInABoundWritesNothing()
{
	Line line;

	line.AssignAndRun(L"param[0:3]", L"$poolfoo[$invalid:3]");

	ExpectNothingWritten(line);
	EXPECT_TRUE(line.factory.warnings.empty());
}

static void TestSourceWrapsByPoolSize()
{
	for (const core::PoolIndexType type : {core::PoolIndexType::RING, core::PoolIndexType::STATIC}) {
		Line line;
		line.factory.pool.Reset(type, {10, 11, 12, 13});

		line.AssignAndRun(L"param[0:3]", L"$poolfoo[-2:1]");
		ExpectParams(0, {12, 13, 10, 11, 104});

		line.AssignAndRun(L"param[8:9]", L"$poolfoo[3:4]");
		ExpectParams(8, {13, 10, 110});
	}
}

static void TestNeverWrittenElementsReadTheDefault()
{
	Line line;
	line.factory.pool.written.erase(1);

	line.AssignAndRun(L"param[0:2]", L"$poolfoo[0:2]");

	ExpectParams(0, {10, POOL_DEFAULT, 12, 103});
	EXPECT_EQ(line.factory.pool.written.size(), 7u);
}

static void TestUpdateParamsOnlyWhenAValueChanged()
{
	Line line;

	line.AssignAndRun(L"param[0:3]", L"$poolfoo[0:3]");
	EXPECT_TRUE(line.context.update_params);

	line.Run();
	EXPECT_FALSE(line.context.update_params);

	// A change in the middle counts, though the last value is the same:
	line.factory.pool.written.at(1).fval = 50;
	line.Run();
	EXPECT_TRUE(line.context.update_params);
	ExpectParams(0, {10, 50, 12, 13});

	// An update that an earlier command asked for stays:
	line.context.update_params = true;
	line.list.commands.back()->run(line.context);
	EXPECT_TRUE(line.context.update_params);
}

static void TestComponentTargetTakesOneRowPerElement()
{
	Line line;

	line.AssignAndRun(L"y[1:3]", L"$poolfoo[0:2]");

	ExpectParams(4, {104, 10, 106, 107, 108, 11, 110, 111, 112, 12, 114});
}

static void TestAnalysisLogsTheLineAndEachValue()
{
	Line line;
	line.context.logging = true;
	line.factory.analyse = true;

	line.AssignAndRun(L"param[0:1]", L"$poolfoo[0:1]");

	const std::vector<std::wstring> &lines = line.context.lines;
	EXPECT_TRUE(lines.size() >= 3u);
	EXPECT_TRUE(lines[lines.size() - 2] == L"  ini param override = 10.000000\n");
	EXPECT_TRUE(lines.back() == L"  ini param override = 11.000000\n");
}

static void ExpectRangeError(const Line &line, const std::wstring &range)
{
	EXPECT_TRUE(line.list.commands.empty());
	EXPECT_EQ(line.env.warnings.size(), 1u);
	EXPECT_TRUE(Contains(line.env.warnings[0].message, POOL_VARIABLE_RANGE_ERROR + range));
}

// The whole line, which the environment knows while a list is read.
static void ExpectQuotesLine(const Line &line, const std::wstring &raw)
{
	EXPECT_TRUE(Contains(line.env.warnings[0].message, L"[CommandListTest] @ [mod]\n   " + raw + L"\n"));
}

static void TestOtherUsesOfARangeAreRejectedWithTheLine()
{
	struct Case {
		const wchar_t *key;
		const wchar_t *value;
		const wchar_t *range;
	};
	const Case cases[] = {
		{L"param[5]", L"$poolfoo[0:3]", L"$poolfoo[0:3]"},
		{L"x1", L"$poolfoo[0:3]", L"$poolfoo[0:3]"},
		{L"param[0:3]", L"$poolfoo[0:3] * 2", L"$poolfoo[0:3]"},
		{L"param[0:3]", L"1 + $poolfoo[0:3]", L"$poolfoo[0:3]"},
	};

	for (const Case &c : cases) {
		Line line;
		const std::wstring raw = std::wstring(c.key) + L" = " + c.value;
		line.env.SetLine(section, &raw);

		EXPECT_FALSE(line.Assign(c.key, c.value));

		ExpectRangeError(line, c.range);
		ExpectQuotesLine(line, raw);
	}
}

static void TestCompoundOperatorsAreRejectedWithTheLine()
{
	for (const wchar_t *const op : {L"+", L"-", L"*", L"/", L"&&"}) {
		Line line;
		const std::wstring raw = std::wstring(L"param[0:3] ") + op + L"= $poolfoo[0:3]";
		line.env.SetLine(section, &raw);

		EXPECT_TRUE(line.Compound(L"param[0:3]", op, L"$poolfoo[0:3]") == CompoundAssignmentResult::INVALID);

		ExpectRangeError(line, L"$poolfoo[0:3]");
		ExpectQuotesLine(line, raw);
	}
}

static void TestAPoolRangeCannotTakeAParamRange()
{
	Line line;
	const std::wstring key = L"$poolfoo[0:3]";

	EXPECT_FALSE(ParseResourceCopyTargetDirective(section, key.c_str(), L"param[0:3]", &ini_namespace, line.list, line.env,
			line.factory));

	ExpectRangeError(line, L"$poolfoo[0:3] = param[0:3]");
}

static void TestTheWholePoolIsNoSource()
{
	Line line;

	EXPECT_FALSE(line.Assign(L"param[0:7]", L"$poolfoo[*]"));

	EXPECT_TRUE(line.list.commands.empty());
	EXPECT_EQ(line.env.warnings.size(), 1u);
	EXPECT_TRUE(Contains(line.env.warnings[0].message, L"Syntax Error: $poolfoo[*]\n"));
}

static void TestARangeOfAnUnknownPoolIsRejected()
{
	Line line;

	EXPECT_FALSE(line.Assign(L"param[0:3]", L"$poolnone[0:3]"));

	ExpectRangeError(line, L"param[0:3] = $poolnone[0:3]");
}

static void TestAFilterPoolGivesItsOwnAdvice()
{
	Line line;
	line.env.filter_pools.insert(L"poolfoo");

	EXPECT_FALSE(line.Assign(L"param[0:3]", L"$poolfoo[0:3]"));

	EXPECT_TRUE(line.list.commands.empty());
	EXPECT_EQ(line.env.warnings.size(), 1u);
	EXPECT_FALSE(Contains(line.env.warnings[0].message, POOL_VARIABLE_RANGE_ERROR));
}

static void TestPoolNamesResolveInTheirNamespace()
{
	Line line;
	line.env.pools[L"pool\\other\\bar"].name = L"PoolBar";

	EXPECT_TRUE(line.Assign(L"param[0:3]", L"$pool\\other\\bar[0:3]"));
	EXPECT_TRUE(line.env.warnings.empty());
}

static void TestFillingAParamRangeIsUnchanged()
{
	Line line;

	line.AssignAndRun(L"param[0:5]", L"0");

	ExpectParams(0, {0, 0, 0, 0, 0, 0, 106});
	EXPECT_TRUE(dynamic_cast<IndexedParamOverride *>(line.list.commands[0].get()) != nullptr);
}

int main()
{
	TestEachIndexTakesTheElementAtItsPosition();
	TestLiteralTargetBoundsReserveTheirRows();
	TestBoundsMayBeExpressions();
	TestABoundIsReadOncePerRun();
	TestUnequalSizesWriteNothing();
	TestInvalidSourceBoundsWriteNothing();
	TestInvalidTargetBoundsWarnOnceAndWriteNothing();
	TestAnInvalidParamReadInABoundWritesNothing();
	TestSourceWrapsByPoolSize();
	TestNeverWrittenElementsReadTheDefault();
	TestUpdateParamsOnlyWhenAValueChanged();
	TestComponentTargetTakesOneRowPerElement();
	TestAnalysisLogsTheLineAndEachValue();
	TestOtherUsesOfARangeAreRejectedWithTheLine();
	TestCompoundOperatorsAreRejectedWithTheLine();
	TestAPoolRangeCannotTakeAParamRange();
	TestTheWholePoolIsNoSource();
	TestARangeOfAnUnknownPoolIsRejected();
	TestAFilterPoolGivesItsOwnAdvice();
	TestPoolNamesResolveInTheirNamespace();
	TestFillingAParamRangeIsUnchanged();
	return 0;
}
