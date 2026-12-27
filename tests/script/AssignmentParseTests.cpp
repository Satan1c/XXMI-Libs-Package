// Variable, IniParams and compound assignment lines, parsed into the portable commands.
#include "Core/Commands/ScriptCommands.h"
#include "Core/Values.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"
#include "Script/Commands/CommandParsers.h"
#include "tests/script/RecordingCommandFactory.h"
#include "tests/script/RecordingParseEnvironment.h"
#include "tests/test_support.h"

#include <string>

using namespace xxmi;

namespace {

const std::wstring ini_namespace = L"mod";

const wchar_t *const section = L"CommandListTest";

struct Lists {
	ScriptProgram pre;
	VariableScope scope;

	Lists()
	{
		scope.emplace_front();
		pre.scope = &scope;
	}
};

void DeclareGlobal(const wchar_t *name, const VariableFlags flags = VariableFlags::NONE)
{
	command_list_globals.insert({name, ScriptVariable(name, 3.0f, flags)});
}

bool Contains(const std::wstring &text, const wchar_t *part)
{
	return text.find(part) != std::wstring::npos;
}

bool ParseVariable(RecordingParseEnvironment &env, Lists &lists, const wchar_t *key, const wchar_t *value,
		const std::wstring *raw = nullptr, const std::wstring &name_space = ini_namespace)
{
	const std::wstring val = value;

	return ParseVariableAssignment(section, key, &val, raw, &lists.pre, &lists.pre, &name_space, env);
}

// The backend ini param operand is not portable,
// so this one reads the stub storage that the commands write to.
class IniParamNode final : public OperandNode {
public:
	explicit IniParamNode(const std::size_t slot) : slot(slot) {}
	float evaluate(ExecutionContext *) override { return *IniParamSlot(slot); }

private:
	std::size_t slot;
};

std::shared_ptr<OperandNode> ResolveIniParam(const std::wstring &token, const OperandLookupScope &)
{
	core::IniParamRef param;

	if (!core::ParseIniParamName(token.c_str(), &param))
		return nullptr;

	return std::make_shared<IniParamNode>(param.slot());
}

class QuietContext final : public ExecutionContext {
public:
	void ScriptLog(const wchar_t *) override {}
};

CompoundAssignmentResult ParseCompound(RecordingParseEnvironment &env, Lists &lists, const wchar_t *key, const wchar_t *value,
		const wchar_t *raw)
{
	RecordingCommandFactory factory;
	const std::wstring val = value;
	const std::wstring raw_line = raw;

	return ParseCompoundAssignment(section, key, &val, &raw_line, &lists.pre, &lists.pre, &ini_namespace, env, factory);
}

}

static void TestFormatLogFloatKeepsTinyValuesVisible()
{
	EXPECT_TRUE(FormatLogFloat(0.5f) == L"0.500000");
	EXPECT_TRUE(FormatLogFloat(0.0f) == L"0.000000");
	EXPECT_TRUE(FormatLogFloat(0.0005f) == L"0.000500000024");
	EXPECT_TRUE(FormatLogFloat(-0.0005f) == L"-0.000500000024");
}

static void TestVariableAssignmentBuildsTheCommand()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$known");

	EXPECT_TRUE(ParseVariable(env, lists, L"$known", L"$x + 1"));
	EXPECT_EQ(lists.pre.commands.size(), 1u);

	const auto &command = dynamic_cast<VariableAssignment &>(*lists.pre.commands[0]);
	EXPECT_TRUE(command.var == &command_list_globals.at(L"$known"));
	EXPECT_EQ(EvaluateParsed(*command.expression), 3.0f);
	EXPECT_TRUE(command.ini_line == L"[CommandListTest] $known = $x + 1");
	EXPECT_TRUE(command.format_value(1.0f) == FormatLogFloat(1.0f));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestLinesThatAreNotVariablesAreLeftAlone()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(!ParseVariable(env, lists, L"x", L"1"));
	EXPECT_TRUE(!ParseVariable(env, lists, L"$PoolFoo[0]", L"1"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(env.warnings.empty());
}

static void TestUnparsableValueAddsNothing()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$known");

	EXPECT_TRUE(!ParseVariable(env, lists, L"$known", L"$nothing"));
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestLockedVariableFailsWithItsError()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$fixed", VariableFlags::LOCKED);

	EXPECT_TRUE(!ParseVariable(env, lists, L"$fixed", L"1"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_TRUE(!env.warnings.empty());
}

static void RunLastCommand(Lists &lists)
{
	QuietContext context;

	lists.pre.commands.back()->run(context);
}

static void TestLocalDeclarationOnly()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring raw = L"local $tmp";

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &raw));
	EXPECT_EQ(lists.pre.static_vars.front().name == L"$tmp", true);
	EXPECT_TRUE(lists.scope.front().contains(L"$tmp"));
	EXPECT_TRUE(env.warnings.empty());
}

static void TestLocalDeclarationStartsAtZeroOnEveryRun()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring raw = L"local $tmp";

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &raw));
	EXPECT_EQ(lists.pre.commands.size(), 1u);

	ScriptVariable &tmp = lists.pre.static_vars.front();
	tmp.fval = 5.0f;
	RunLastCommand(lists);
	EXPECT_EQ(tmp.fval, 0.0f);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] local $tmp = 0");
}

static void TestLocalDeclarationWithValue()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(ParseVariable(env, lists, L"local $tmp", L"$x"));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(dynamic_cast<VariableAssignment &>(*lists.pre.commands[0]).var == lists.scope.front().at(L"$tmp"));
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] local $tmp = $x");
}

static void TestIllegalLocalNamesWarn()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring bad = L"local $Bad";
	const std::wstring twice = L"local $tmp";

	EXPECT_TRUE(!ParseVariable(env, lists, L"", L"", &bad));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Illegal local variable name:  \"$Bad\"\n - [CommandListTest]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &twice));
	EXPECT_TRUE(!ParseVariable(env, lists, L"", L"", &twice));
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(env.warnings[1].message == L"Illegal redeclaration of local variable \"$tmp\"\n - [CommandListTest]\n");
}

static void TestLocalMaskingAGlobalIsOnlyANotice()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$masked");
	const std::wstring raw = L"local $masked";

	EXPECT_TRUE(ParseVariable(env, lists, L"", L"", &raw));
	EXPECT_TRUE(env.warnings.empty());
	EXPECT_EQ(env.notices.size(), 1u);
	EXPECT_TRUE(env.notices[0] == L"Local \"$masked\" masks a global variable with the same name\n - [CommandListTest]\n");
}

static void TestUserConfigRemembersWhatIsNoLongerPersistent()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring saved_user_config = core_state().config.user_config;
	DeclareGlobal(L"$notpersistent");
	core_state().config.user_config = L"user";

	EXPECT_TRUE(!ParseVariable(env, lists, L"$notpersistent", L"2.5", nullptr, L"user"));
	EXPECT_TRUE(!ParseVariable(env, lists, L"$gone", L"1.5", nullptr, L"user"));
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_EQ(unknown_variables.at(L"$notpersistent"), 2.5f);
	EXPECT_EQ(unknown_variables.at(L"$gone"), 1.5f);

	core_state().config.user_config = saved_user_config;
}

// The first load can run before the user config is known, and the root ini has no namespace either.
static void TestRootIniIsNotAnUnknownUserConfig()
{
	RecordingParseEnvironment env;
	Lists lists;
	const std::wstring saved_user_config = core_state().config.user_config;
	DeclareGlobal(L"$rootglobal");
	core_state().config.user_config.clear();

	EXPECT_TRUE(ParseVariable(env, lists, L"$rootglobal", L"2.5", nullptr, L""));
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(!ParseVariable(env, lists, L"$rootmissing", L"1.5", nullptr, L""));
	EXPECT_TRUE(!unknown_variables.contains(L"$rootglobal"));
	EXPECT_TRUE(!unknown_variables.contains(L"$rootmissing"));

	core_state().config.user_config = saved_user_config;
}

static void TestIniParamOverrideReservesItsSlot()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	const std::wstring val = L"$x * 2";
	const int reserved_before = core_state().config.iniParamsReserved;

	EXPECT_TRUE(ParseIniParamOverride(section, L"y3", &val, &lists.pre, &ini_namespace, env, factory));
	EXPECT_EQ(lists.pre.commands.size(), 1u);

	const auto &command = dynamic_cast<ParamOverride &>(*lists.pre.commands[0]);
	EXPECT_EQ(EvaluateParsed(*command.expression), 4.0f);
	EXPECT_TRUE(command.ini_line == L"[CommandListTest] y3 = $x * 2");
	EXPECT_TRUE(core_state().config.iniParamsReserved > reserved_before);
}

static void TestIniParamOverrideRejectsOtherKeys()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	const std::wstring val = L"1";

	EXPECT_TRUE(!ParseIniParamOverride(section, L"notaparam", &val, &lists.pre, &ini_namespace, env, factory));
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void TestIndexedIniParamWarnsOnABadKey()
{
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;
	const std::wstring val = L"1";

	EXPECT_TRUE(!ParseIniParamOverride(section, L"param[]", &val, &lists.pre, &ini_namespace, env, factory));
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Empty IniParam index: param[]\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
}

static void TestCompoundVariableAssignment()
{
	RecordingParseEnvironment env;
	Lists lists;
	// The fake operand registry resolves "$x" only, which the expression "$x + (1)" names.
	DeclareGlobal(L"$x");

	EXPECT_TRUE(ParseCompound(env, lists, L"$x +", L"1", L"$x += 1") == CompoundAssignmentResult::PARSED);
	EXPECT_EQ(lists.pre.commands.size(), 1u);
	EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] $x += 1");
}

static void TestCompoundErrorsAreInvalidAndReported()
{
	RecordingParseEnvironment env;
	Lists lists;
	DeclareGlobal(L"$known");

	EXPECT_TRUE(ParseCompound(env, lists, L"$nope +", L"1", L"$nope += 1") == CompoundAssignmentResult::INVALID);
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(Contains(env.warnings[0].message, L"Unknown compound assignment target"));

	EXPECT_TRUE(ParseCompound(env, lists, L"local $t +", L"1", L"local $t += 1") == CompoundAssignmentResult::INVALID);
	EXPECT_EQ(env.warnings.size(), 2u);
	EXPECT_TRUE(Contains(env.warnings[1].message, L"Compound assignment cannot declare a local variable"));
	EXPECT_TRUE(lists.pre.commands.empty());
}

static void RegisterIniParams(RecordingParseEnvironment &env)
{
	env.operands.add_resolver(OperandStage::IniParam, ResolveIniParam);
}

static void TestCompoundIniParamAppliesEveryOperator()
{
	struct Case {
		const wchar_t *op;
		float expected;
	};
	// Applied to 6 with a right hand side of 2:
	const Case cases[] = {{L"+", 8}, {L"-", 4}, {L"*", 12}, {L"/", 3}, {L"//", 3}, {L"%", 0}, {L"**", 36},
			{L"<<", 24}, {L">>", 1}, {L"&", 2}, {L"|", 6}, {L"^", 4}, {L"&&", 1}, {L"||", 1}};

	for (const Case &c : cases) {
		RecordingParseEnvironment env;
		RegisterIniParams(env);
		Lists lists;
		const std::wstring key = std::wstring(L"x1 ") + c.op;
		const std::wstring raw = key + L"= 2";
		*IniParamSlot(4) = 6.0f;

		EXPECT_TRUE(ParseCompound(env, lists, key.c_str(), L"2", raw.c_str()) == CompoundAssignmentResult::PARSED);
		EXPECT_EQ(lists.pre.commands.size(), 1u);
		EXPECT_TRUE(dynamic_cast<ParamOverride &>(*lists.pre.commands[0]).slot == 4u);
		EXPECT_TRUE(lists.pre.commands[0]->ini_line == L"[CommandListTest] " + raw);

		RunLastCommand(lists);
		EXPECT_EQ(*IniParamSlot(4), c.expected);
		EXPECT_TRUE(env.warnings.empty());
	}
}

static void TestCompoundIniParamReadsAVariable()
{
	RecordingParseEnvironment env;
	RegisterIniParams(env);
	Lists lists;
	*IniParamSlot(9) = 5.0f;

	EXPECT_TRUE(ParseCompound(env, lists, L"y2 *", L"$x", L"y2 *= $x") == CompoundAssignmentResult::PARSED);

	RunLastCommand(lists);
	EXPECT_EQ(*IniParamSlot(9), 10.0f);
}

static void TestCompoundIndexedIniParamAppliesToEachElement()
{
	RecordingParseEnvironment env;
	RegisterIniParams(env);
	Lists lists;
	for (std::size_t i = 0; i < 8; ++i)
		*IniParamSlot(i) = static_cast<float>(i);

	EXPECT_TRUE(ParseCompound(env, lists, L"x[1] *", L"3", L"x[1] *= 3") == CompoundAssignmentResult::PARSED);
	RunLastCommand(lists);
	EXPECT_EQ(*IniParamSlot(4), 12.0f);

	EXPECT_TRUE(ParseCompound(env, lists, L"param[2:3] +", L"$x", L"param[2:3] += $x") == CompoundAssignmentResult::PARSED);
	EXPECT_TRUE(dynamic_cast<IndexedParamOverride *>(lists.pre.commands.back().get()) != nullptr);
	RunLastCommand(lists);
	EXPECT_EQ(*IniParamSlot(2), 4.0f);
	EXPECT_EQ(*IniParamSlot(3), 5.0f);
	EXPECT_EQ(*IniParamSlot(1), 1.0f);
	EXPECT_TRUE(env.warnings.empty());
}

static void TestCompoundIndexedIniParamWarnsOnABadKey()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(ParseCompound(env, lists, L"param[] +", L"1", L"param[] += 1") == CompoundAssignmentResult::INVALID);
	EXPECT_TRUE(lists.pre.commands.empty());
	EXPECT_EQ(env.warnings.size(), 1u);
	EXPECT_TRUE(env.warnings[0].message == L"Empty IniParam index: param[]\n - [CommandListTest] @ [mod]\n");
	EXPECT_TRUE(!env.warnings[0].monospace);
}

static void TestNotACompoundLineIsLeftAlone()
{
	RecordingParseEnvironment env;
	Lists lists;

	EXPECT_TRUE(ParseCompound(env, lists, L"$known", L"1", L"$known = 1") == CompoundAssignmentResult::NOT_COMPOUND);
	EXPECT_TRUE(ParseCompound(env, lists, L"notaparam +", L"1", L"notaparam += 1") == CompoundAssignmentResult::NOT_COMPOUND);
	EXPECT_TRUE(env.warnings.empty());
	EXPECT_TRUE(lists.pre.commands.empty());
}

// What one line on SoundFoo left behind.
struct SoundLine {
	RecordingParseEnvironment env;
	RecordingCommandFactory factory;
	Lists lists;

	SoundLine()
	{
		env.sounds[L"soundfoo"].name = L"soundfoo";
	}

	bool Assign(const wchar_t *key, const std::wstring &value)
	{
		return ParseSoundPropertyAssignment(section, key, &value, &lists.pre, &ini_namespace, env, factory);
	}

	CompoundAssignmentResult Compound(const wchar_t *key, const std::wstring &value, const std::wstring &raw)
	{
		return ParseCompoundAssignment(section, key, &value, &raw, &lists.pre, &lists.pre, &ini_namespace, env, factory);
	}
};

static void TestSoundPropertiesAreSetByTheNamesTheyAreReadBy()
{
	const struct { const wchar_t *key; SoundProperty property; } cases[] = {
		{L"soundfoo->volume", SoundProperty::VOLUME},
		{L"soundfoo->speed", SoundProperty::SPEED},
	};

	for (const auto &entry : cases) {
		SoundLine line;

		EXPECT_TRUE(line.Assign(entry.key, L"$x * 0.75"));
		EXPECT_EQ(line.factory.sound_settings.size(), 1u);

		const SetSoundPropertySpec &spec = line.factory.sound_settings[0];
		EXPECT_TRUE(spec.target.sound == &line.env.sounds[L"soundfoo"]);
		EXPECT_TRUE(spec.property == entry.property);
		EXPECT_EQ(EvaluateParsed(*spec.value), 1.5f);
		EXPECT_TRUE(spec.compound_operator == nullptr);

		EXPECT_EQ(line.lists.pre.commands.size(), 1u);
		EXPECT_TRUE(line.lists.pre.commands[0]->ini_line == L"[CommandListTest] " + std::wstring(entry.key) + L" = $x * 0.75");
		EXPECT_TRUE(line.env.warnings.empty());
	}
}

static void TestSoundPropertyFindsTheSoundOfItsNamespace()
{
	SoundLine line;
	line.env.sounds[L"sound\\mod\\foo"].name = L"sound\\mod\\foo";

	EXPECT_TRUE(line.Assign(L"soundfoo->volume", L"1"));
	EXPECT_TRUE(line.factory.sound_settings[0].target.sound == &line.env.sounds[L"sound\\mod\\foo"]);
}

static void TestSoundPropertiesOfAPoolElement()
{
	SoundLine line;
	line.env.pools[L"poolfoo"].name = L"PoolFoo";

	EXPECT_TRUE(line.Assign(L"poolfoo[$i]->volume", L"$x * 0.75"));
	EXPECT_TRUE(line.Compound(L"poolfoo[$i]->speed +", L"0.5", L"PoolFoo[$i]->Speed += 0.5") == CompoundAssignmentResult::PARSED);
	EXPECT_TRUE(line.Assign(L"poolfoo[$i]->position", L"1"));
	EXPECT_EQ(line.env.warnings.size(), 1u);
	EXPECT_TRUE(Contains(line.env.warnings[0].message, L"poolfoo[$i]->position can only be read"));

	EXPECT_EQ(line.factory.sound_settings.size(), 2u);
	for (const SetSoundPropertySpec &spec : line.factory.sound_settings) {
		EXPECT_TRUE(spec.target.element->pool == &line.env.pools[L"poolfoo"]);
		EXPECT_EQ(EvaluateParsed(*spec.target.element->pool_dynamic_index), 3.0f);
	}
	EXPECT_TRUE(line.factory.sound_settings[1].property == SoundProperty::SPEED);
}

static void TestSoundPropertiesOfAPoolRange()
{
	SoundLine line;
	line.env.pools[L"poolfoo"].name = L"PoolFoo";

	EXPECT_TRUE(line.Assign(L"poolfoo[*]->volume", L"$x * 0.75"));
	EXPECT_TRUE(line.Assign(L"poolfoo[$i:$x]->speed", L"1.5"));
	EXPECT_TRUE(line.env.warnings.empty());
	EXPECT_EQ(line.factory.sound_settings.size(), 2u);
	for (const SetSoundPropertySpec &spec : line.factory.sound_settings)
		EXPECT_TRUE(spec.target.NamesRange());
}

static void TestCompoundOnASoundRangeIsRefused()
{
	for (const wchar_t *key : {L"poolfoo[*]->volume *", L"poolfoo[0:3]->volume *"}) {
		SoundLine line;
		line.env.pools[L"poolfoo"].name = L"PoolFoo";

		EXPECT_TRUE(line.Compound(key, L"0.5", L"PoolFoo[*]->Volume *= 0.5") == CompoundAssignmentResult::INVALID);
		EXPECT_EQ(line.env.warnings.size(), 1u);
		EXPECT_TRUE(Contains(line.env.warnings[0].message, L"must be a single sound"));
		EXPECT_TRUE(line.lists.pre.commands.empty());
	}
}

static void TestReadOnlySoundPropertiesWarn()
{
	for (const wchar_t *key : {L"soundfoo->position", L"soundfoo->length", L"soundfoo->playing", L"soundfoo->status"}) {
		SoundLine line;

		EXPECT_TRUE(line.Assign(key, L"1"));
		EXPECT_EQ(line.env.warnings.size(), 1u);
		EXPECT_TRUE(Contains(line.env.warnings[0].message, L" can only be read"));
		EXPECT_TRUE(line.lists.pre.commands.empty());
	}
}

static void TestLinesThatNameNoSoundPropertyAreLeftAlone()
{
	SoundLine line;

	for (const wchar_t *key : {L"soundfoo", L"soundfoo->pitch", L"soundbar->volume", L"$x"})
		EXPECT_FALSE(line.Assign(key, L"1"));

	EXPECT_TRUE(line.env.warnings.empty());
	EXPECT_TRUE(line.lists.pre.commands.empty());
}

static void TestUnparsableSoundValueAddsNothing()
{
	SoundLine line;

	EXPECT_FALSE(line.Assign(L"soundfoo->volume", L"???"));
	EXPECT_EQ(line.env.warnings.size(), 1u);
	EXPECT_TRUE(line.lists.pre.commands.empty());
}

static void TestConstantSoundValueOutsideItsRangeWarns()
{
	const struct { const wchar_t *key, *value, *warning; } cases[] = {
		{L"soundfoo->speed", L"0.25", L"soundfoo->speed must be between 0.5 and 2\n"},
		{L"soundfoo->speed", L"1 + 2", L"soundfoo->speed must be between 0.5 and 2\n"},
		{L"soundfoo->volume", L"-1", L"soundfoo->volume must be between 0 and 16777216\n"},
		{L"soundfoo->volume", L"0 / 0", L"soundfoo->volume is set to something that is not a number"},
	};

	for (const auto &entry : cases) {
		SoundLine line;

		EXPECT_TRUE(line.Assign(entry.key, entry.value));
		EXPECT_EQ(line.env.warnings.size(), 1u);
		EXPECT_TRUE(Contains(line.env.warnings[0].message, entry.warning));
		EXPECT_EQ(line.lists.pre.commands.size(), 1u);
	}

	for (const wchar_t *limit : {L"0.5", L"2"}) {
		SoundLine line;

		EXPECT_TRUE(line.Assign(L"soundfoo->speed", limit));
		EXPECT_TRUE(line.env.warnings.empty());
	}
}

// Reading the target in the value would evaluate an index such as random(4) a second time.
static void TestCompoundSoundPropertyLeavesItsTargetOutOfTheValue()
{
	SoundLine line;

	EXPECT_TRUE(line.Compound(L"soundfoo->volume -", L"$x", L"SoundFoo->Volume -= $x") == CompoundAssignmentResult::PARSED);
	EXPECT_EQ(line.factory.sound_settings.size(), 1u);

	const SetSoundPropertySpec &spec = line.factory.sound_settings[0];
	EXPECT_EQ(EvaluateParsed(*spec.value), 2.0f);
	EXPECT_EQ(spec.compound_operator->combine(3.0f, 2.0f), 1.0f);
	EXPECT_EQ(line.lists.pre.commands.size(), 1u);
	EXPECT_TRUE(line.env.warnings.empty());

	EXPECT_TRUE(line.Compound(L"soundfoo->position +", L"1", L"SoundFoo->Position += 1") == CompoundAssignmentResult::PARSED);
	EXPECT_TRUE(Contains(line.env.warnings[0].message, L" can only be read"));
}

int main()
{
	TestFormatLogFloatKeepsTinyValuesVisible();
	TestVariableAssignmentBuildsTheCommand();
	TestLinesThatAreNotVariablesAreLeftAlone();
	TestUnparsableValueAddsNothing();
	TestLockedVariableFailsWithItsError();
	TestLocalDeclarationOnly();
	TestLocalDeclarationStartsAtZeroOnEveryRun();
	TestLocalDeclarationWithValue();
	TestIllegalLocalNamesWarn();
	TestLocalMaskingAGlobalIsOnlyANotice();
	TestUserConfigRemembersWhatIsNoLongerPersistent();
	TestRootIniIsNotAnUnknownUserConfig();
	TestIniParamOverrideReservesItsSlot();
	TestIniParamOverrideRejectsOtherKeys();
	TestIndexedIniParamWarnsOnABadKey();
	TestCompoundVariableAssignment();
	TestCompoundErrorsAreInvalidAndReported();
	TestCompoundIniParamAppliesEveryOperator();
	TestCompoundIniParamReadsAVariable();
	TestCompoundIndexedIniParamAppliesToEachElement();
	TestCompoundIndexedIniParamWarnsOnABadKey();
	TestNotACompoundLineIsLeftAlone();
	TestSoundPropertiesAreSetByTheNamesTheyAreReadBy();
	TestSoundPropertyFindsTheSoundOfItsNamespace();
	TestSoundPropertiesOfAPoolElement();
	TestSoundPropertiesOfAPoolRange();
	TestCompoundOnASoundRangeIsRefused();
	TestReadOnlySoundPropertiesWarn();
	TestLinesThatNameNoSoundPropertyAreLeftAlone();
	TestUnparsableSoundValueAddsNothing();
	TestConstantSoundValueOutsideItsRangeWarns();
	TestCompoundSoundPropertyLeavesItsTargetOutOfTheValue();
	return 0;
}
