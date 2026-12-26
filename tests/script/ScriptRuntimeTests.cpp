#include "Script/Commands/CommandRegistry.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Script/Expressions/ExpressionParser.h"
#include "Script/Host/IniHost.h"
#include "Script/Ini/IniDocument.h"
#include "Script/Ini/IniIncludes.h"
#include "Core/State/CoreState.h"
#include "tests/script/ScriptTestRunner.h"
#include "tests/test_support.h"

#include <cmath>
#include <limits>
#include <sstream>

using namespace xxmi;

static CoreState state;

CoreState &core_state()
{
	return state;
}

namespace {

std::vector<std::wstring> warnings;

// CommandParser is a function pointer, so parser-table lambdas cannot capture;
// hits are recorded here instead.
std::vector<int> host_hits;

// The IniHostPolicy callbacks are function pointers too,
// so the stub evaluator's records live here as well.
std::vector<std::wstring> host_evaluated;
std::vector<std::wstring> host_logged;

bool IniHostStubEvaluate(const wchar_t *section, const wchar_t *key,
		const std::wstring &value, const std::wstring &,
		const wchar_t *, bool,
		bool &, bool &parsed, float &out)
{
	host_evaluated.push_back(
			std::wstring(section) + L"/" + key + L"=" + value);

	if (value == L"2 * $bar") {
		parsed = true;
		out = 16.0f;
		return true;
	}

	// The stub never warns itself;
	// the host formats the diagnostic from `parsed` and the type name.
	// A value that parsed but could not be evaluated sets parsed;
	// a parse failure leaves it false.
	if (value == L"$undefined_var") {
		parsed = true;
		return false;
	}

	parsed = false;
	return false;
}

void IniHostStubWarn(const std::wstring &message)
{
	warnings.push_back(message);
}

void IniHostStubLogDebug(const std::wstring &message)
{
	host_logged.push_back(message);
}

void IniHostStubLogInt(const wchar_t *key, const int value)
{
	host_logged.push_back(std::wstring(key) + L"=" + std::to_wstring(value));
}

void IniHostStubLogBool(const wchar_t *key, const bool value)
{
	host_logged.push_back(std::wstring(key) + L"=" + (value ? L"1" : L"0"));
}

void IniHostStubLogFloat(const wchar_t *key, const float value)
{
	host_logged.push_back(std::wstring(key) + L"=" + std::to_wstring(value));
}

const std::wstring *IniHostStubSectionNamespace(const wchar_t *)
{
	return nullptr;
}

bool IsCommandList(const wchar_t *section)
{
	return std::wstring_view(section).starts_with(L"CommandList");
}

bool IsSettings(const wchar_t *section)
{
	return std::wstring_view(section) == L"Settings";
}

void TestIniParsing()
{
	const IniParsePolicy policy = {
		.namespace_section = [](const std::wstring *section, const std::wstring *source, std::wstring *out) {
			if (!IsCommandList(section->c_str()))
				return false;

			*out = L"CommandList\\" + *source + L"\\" + section->substr(11);
			return true;
		},
		.is_command_list_section = IsCommandList,
		.is_regular_section = IsSettings,
		.allow_lines_without_equals = IsCommandList,
		.allow_duplicate_key = [](const wchar_t *, const wchar_t *) { return false; },
		.get_deprecated_name = [](const wchar_t *, const wchar_t *, std::wstring *) { return false; },
		.parse_preamble = [](std::wstring *line, std::wstring *source) {
			if (*line == L"condition = 0")
				return false;
			if (*line == L"namespace = renamed")
				*source = L"renamed";
			return true;
		},
		.log_info = [](const std::wstring &) {},
		.warn = [](const std::wstring &message) { warnings.push_back(message); },
	};

	IniSections sections;
	std::wistringstream main(L"[Settings]\nkey = first; inline\nKEY = second\n"
			L"[CommandListMain]\nif 1\nrun = first\nrun = second\nendif\n");
	ParseIniStream(sections, main, nullptr, policy);
	EXPECT_TRUE(sections.at(L"settings").kv_map.at(L"KEY") == L"first; inline");
	EXPECT_EQ(sections.at(L"Settings").kv_vec.size(), static_cast<size_t>(2));
	const auto &commands = sections.at(L"commandlistmain").kv_vec;
	EXPECT_TRUE(commands.size() == 4 && commands.front().raw_line == L"if 1");
	EXPECT_TRUE(commands[1].second == L"first" && commands[2].second == L"second");
	EXPECT_TRUE(warnings == std::vector<std::wstring>{L"Duplicate key found: KEY\n - [Settings] @ []\n"});

	const std::wstring source = L"source";
	std::wistringstream included(L"namespace = renamed\n[Settings]\nkey = included\n"
			L"[CommandListMod]\nrun = included\n");
	ParseIniStream(sections, included, &source, policy);
	EXPECT_TRUE(sections.at(L"settings").kv_map.at(L"key") == L"included");
	const auto &section = sections.at(L"CommandList\\renamed\\Mod");
	EXPECT_TRUE(section.ini_namespace == L"renamed" && section.ini_path == L"source");
	EXPECT_TRUE(section.kv_vec.front().ini_namespace == L"renamed");

	std::wistringstream excluded(L"condition = 0\n[Settings]\nkey = ignored\n");
	ParseIniStream(sections, excluded, &source, policy);
	EXPECT_TRUE(sections.at(L"settings").kv_map.at(L"key") == L"included");
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
}

void TestIniProgram()
{
	IniSectionVector entries;
	const auto add = [&](std::wstring key, std::wstring value, std::wstring text,
			const std::wstring &source = L"mod") {
		entries.emplace_back(std::move(key), std::move(value), std::move(text), source);
	};
	add(L"Mode", L"First", L"Mode = First");
	add(L"MODE", L"Second", L"MODE = Second");
	add(L"pre RUN", L"First", L"pre RUN = First");
	add(L"Post run", L"Second", L"Post run = Second");
	add(L"Run", L"without phase", L"Run = without phase");
	add(L"Unknown", L"No", L"Unknown = No");
	add(L"Unknown", L"No", L"Unknown = No", L"user");
	constexpr const wchar_t *const whitelist[] = {L"mode", nullptr};
	ScriptProgram pre, post;
	int parsed = 0;
	warnings.clear();

	CompileIniProgram(L"Test", entries, pre, &post, whitelist, L"user",
		[&](const IniCommandLine &line) {
			EXPECT_TRUE(std::wstring_view(line.section) == L"Test");
			EXPECT_TRUE(line.pre == &pre && line.post == &post);
			EXPECT_TRUE(pre.scope && pre.scope == post.scope);
			EXPECT_TRUE(!pre.post && post.post);
			if (std::wstring_view(line.key) != L"run")
				return false;

			if (parsed == 0) {
				EXPECT_TRUE(line.explicit_destination == &pre && line.destination == &pre);
				EXPECT_TRUE(*line.value == L"first" && *line.raw == L"pre run = first");
			} else if (parsed == 1) {
				EXPECT_TRUE(line.explicit_destination == &post && line.destination == &post);
				EXPECT_TRUE(*line.value == L"second");
			} else {
				EXPECT_TRUE(line.explicit_destination == nullptr && line.destination == &pre);
			}
			++parsed;
			return true;
		},
		[](const std::wstring &message) { warnings.push_back(message); });

	EXPECT_TRUE(parsed == 3 && pre.scope == nullptr && post.scope == nullptr);
	EXPECT_EQ(warnings.size(), static_cast<size_t>(2));
	EXPECT_TRUE(warnings[0] == L"Duplicate non-command list key found: mode\n - [Test]\n");
	EXPECT_TRUE(warnings[1] == L"Unrecognised entry: unknown = no\n - [Test] @ [mod]\n");
}

void TestBareCommands()
{
	IniSectionVector entries;
	for (const wchar_t *text : { L"DrawAuto", L"post DrawAuto", L"DrawIndexed" })
		entries.emplace_back(L"", L"", text, L"mod");

	ScriptProgram pre, post;
	std::vector<const ScriptProgram *> destinations;
	warnings.clear();

	CompileIniProgram(L"Test", entries, pre, &post, nullptr, L"",
		[&](const IniCommandLine &line) {
			if (std::wstring_view(line.key) != L"drawauto")
				return false;

			EXPECT_TRUE(line.value->empty());
			destinations.push_back(line.destination);
			return true;
		},
		[](const std::wstring &message) { warnings.push_back(message); });

	EXPECT_TRUE((destinations == std::vector<const ScriptProgram *>{ &pre, &post }));
	EXPECT_EQ(warnings.size(), static_cast<size_t>(1));
	EXPECT_EQ(warnings[0], std::wstring(L"Unrecognised entry: drawindexed\n - [Test] @ [mod]\n"));
}

struct NoopCommand : ScriptCommand {
	void run(ExecutionContext &) override {}
};

struct TestConditional : NoopCommand, ConditionalBranches {
	explicit TestConditional(const bool else_if = false) : ConditionalBranches(else_if) {}
};

struct TestElse : NoopCommand, ElseMarker {};

void TestConditionalBranches()
{
	const auto outer = std::make_shared<TestConditional>();
	const auto inner = std::make_shared<TestConditional>(true);
	const auto body = std::make_shared<NoopCommand>();
	const auto fallback = std::make_shared<NoopCommand>();
	const auto marker = std::make_shared<TestElse>();
	outer->ini_line = L"if";
	inner->ini_line = L"else if";
	ScriptProgram pre, post;
	pre.commands = {outer, marker, inner, body, marker, fallback};
	post.commands = {outer, marker, inner, fallback};

	EXPECT_TRUE(CloseConditionalBranches(pre, false));
	EXPECT_TRUE(CloseConditionalBranches(post, true));
	EXPECT_TRUE(outer->pre_finalised && outer->post_finalised && outer->has_nested_else_if);
	EXPECT_TRUE(pre.commands.size() == 1 && post.commands.size() == 1);
	EXPECT_TRUE(outer->false_commands_pre->commands == ScriptProgram::Commands{inner});
	EXPECT_TRUE(outer->false_commands_post->commands == ScriptProgram::Commands{inner});
	EXPECT_TRUE(inner->true_commands_pre->commands == ScriptProgram::Commands{body});
	EXPECT_TRUE(inner->false_commands_pre->commands == ScriptProgram::Commands{fallback});
	EXPECT_TRUE(inner->true_commands_post->commands == ScriptProgram::Commands{fallback});
	EXPECT_TRUE(inner->false_commands_post->commands.empty());
	EXPECT_TRUE(!CloseConditionalBranches(pre, false));
}

void TestVariableLookup()
{
	const std::wstring source = L"Mods\\Example";
	const std::wstring empty;
	EXPECT_TRUE(valid_variable_name(L"$variable_1"));
	EXPECT_TRUE(!valid_variable_name(L"$1variable"));

	const auto name = get_namespaced_var_name_lower(L"$value", &source);
	EXPECT_TRUE(name == L"$\\mods\\example\\value");
	command_list_globals.try_emplace(L"$value", L"$value", 1, VariableFlags::GLOBAL);
	command_list_globals.try_emplace(name, name, 2, VariableFlags::GLOBAL);

	ScriptVariable *value = nullptr;
	EXPECT_TRUE(find_global_variable(L"$VALUE", &source, &value) && value->fval == 2);
	EXPECT_TRUE(find_global_variable(L"$VALUE", &empty, &value) && value->fval == 1);

	command_list_globals.erase(name);
	EXPECT_TRUE(find_global_variable(L"$VALUE", &source, &value) && value->fval == 1);
	command_list_globals.clear();
}

void TestCommandRegistry()
{
	std::wstring value = L"input";
	IniCommandLine line = {};
	line.value = &value;
	const CommandParser parsers[] = {
		[](const IniCommandLine &line) {
			*line.value += L" first";
			return false;
		},
		[](const IniCommandLine &line) {
			*line.value += L" second";
			return true;
		},
		[](const IniCommandLine &) { EXPECT_TRUE(false); return true; },
	};

	EXPECT_TRUE(ParseScriptCommand(line, parsers));
	EXPECT_TRUE(value == L"input first second");
}

struct RecordCommand : ScriptCommand {
	std::vector<int> &calls;
	GraphicsApi api;
	bool abort;

	RecordCommand(std::vector<int> &calls, const GraphicsApi api, const bool abort = false) :
		calls(calls), api(api), abort(abort)
	{}

	void run(ExecutionContext &context) override
	{
		EXPECT_TRUE(context.event.api == api);
		EXPECT_TRUE(context.event.type == GraphicsEventType::Draw);
		EXPECT_TRUE(context.event.draw && context.event.draw->VertexCount == 3);
		calls.push_back(context.recursion);
		context.aborted = abort;
	}
};

struct Observer : ScriptRunObserver {
	std::string order;
	[[nodiscard]] bool ProfileCommands() const override { return true; }
	void RecursionLimit(const ScriptProgram &) override { order += '!'; }
	void BeginBlock(const ExecutionContext &) override { order += '{'; }
	void EndBlock(const ExecutionContext &) override { order += '}'; }
	void BeginCommand(ScriptCommand &, ScriptRunTiming &) override { order += '+'; }
	void EndCommand(ScriptCommand &, const ExecutionContext &, const ScriptRunTiming &) override { order += '-'; }
};

void TestRuntime()
{
	DrawMetadata draw{};
	draw.VertexCount = 3;
	vulkan::ScriptContext context(GraphicsEventType::Draw, &draw);
	ScriptProgram source, destination;
	std::vector<int> calls;
	source.commands.push_back(std::make_shared<RecordCommand>(calls, GraphicsApi::Vulkan, true));
	source.commands.push_back(std::make_shared<RecordCommand>(calls, GraphicsApi::Vulkan));

	EXPECT_TRUE(destination.SetSourceCommandList(&source));
	EXPECT_TRUE(!source.SetSourceCommandList(&destination));
	EXPECT_TRUE(&BranchForPhase(context, source, destination) == &source);
	context.post = true;
	EXPECT_TRUE(&BranchForPhase(context, source, destination) == &destination);

	Observer observer;
	RunScriptProgram(destination, context, true, &observer);
	EXPECT_TRUE(calls == std::vector{1});
	EXPECT_TRUE(observer.order == "{+-}");
	EXPECT_TRUE(context.aborted && context.recursion == 0);

	context.aborted = false;
	context.recursion = 257;
	RunScriptProgram(destination, context, true, &observer);
	EXPECT_TRUE(calls.size() == 1 && observer.order == "{+-}!");
}

void TestExpressionLiterals()
{
	float value;
	std::size_t length;
	EXPECT_TRUE(ParseFloatToken(L"0b101+4", value, length) && value == 5 && length == 5);
	EXPECT_TRUE(ParseFloatToken(L"+.5*2", value, length) && value == 0.5f && length == 3);
	EXPECT_TRUE(ParseFloatToken(L"-1e999", value, length) && std::isinf(value) && std::signbit(value));
	EXPECT_TRUE(ParseFloatToken(L"-1e-999", value, length) && value == 0 && std::signbit(value));
	EXPECT_TRUE(!ParseFloatToken(L"not-a-number", value, length));
	EXPECT_TRUE(TryParseFloatLiteral(L"", value) && value == 0);
	EXPECT_TRUE(TryParseFloatLiteral(L"0x1p3", value) && value == 8);
	EXPECT_TRUE(!TryParseFloatLiteral(L"1+2", value));
	int integer;
	EXPECT_TRUE(TryParseIntLiteral(L"  +32", integer) && integer == 32);
	EXPECT_TRUE(TryParseIntLiteral(L"999999999999999999999", integer) && integer == std::numeric_limits<int>::max());
	EXPECT_TRUE(TryParseIntLiteral(L"-999999999999999999999", integer) && integer == std::numeric_limits<int>::min());
	EXPECT_TRUE(!TryParseIntLiteral(L"1.1", integer));
	std::uint64_t hash;
	EXPECT_TRUE(ParseHashToken(L"0x1abc", hash, length) && hash == 0x1abc && length == 6);
	EXPECT_TRUE(!ParseHashToken(L"0x10000000000000000", hash, length));
}

void TestIniHost()
{
	const CommandParser table[] = {
		[](const IniCommandLine &line) {
			if (std::wstring_view(line.key) == L"run") {
				host_hits.push_back(1);
				return true;
			}
			return false;
		},
	};

	constexpr IniCommandLine line = {
		.section = L"CommandListMain", .key = L"run", .value = nullptr, .raw = nullptr, .destination = nullptr, .explicit_destination = nullptr,
		.pre = nullptr, .post = nullptr, .name_space = nullptr,
	};
	EXPECT_TRUE(host::ParseCommandListLine(line, table));
	EXPECT_TRUE(!host::ParseCommandListLine(
			{.section = L"CommandListMain", .key = L"other", .value = nullptr, .raw = nullptr, .destination = nullptr,
			 .explicit_destination = nullptr, .pre = nullptr, .post = nullptr, .name_space = nullptr}, table));
	EXPECT_TRUE(host_hits.size() == 1);

	// Settings getters over a hand-built section.
	// GetIniInt/Bool/Float read kv_map (case-insensitive);
	// GetIniSection hands out kv_vec.
	IniSections sections;
	sections[L"settings"].kv_map[L"count"] = L"42";
	const std::wstring key = L"count", val = L"42", raw = L"count = 42";
	sections[L"settings"].kv_vec.emplace_back(key, val, raw, key);

	bool found = false;
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"count", 0, &found) == 42);
	EXPECT_TRUE(found);
	EXPECT_TRUE(host::GetIniBool(sections, L"Settings", L"missing", true, &found)
			&& !found);
	EXPECT_TRUE(host::GetIniSection(sections, nullptr, L"missing") == false);

	// Without a policy,
	// a non-literal value silently falls back to the default and nothing is logged.
	constexpr host::IniHostPolicy default_policy{};
	host::SetIniHostPolicy(default_policy);

	warnings.clear();
	sections[L"settings"].kv_map[L"expr"] = L"2 * $bar";
	sections[L"settings"].kv_map[L"empty"] = L"";
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"expr", -1, &found) == -1);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(warnings.empty());
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"empty", -1, &found) == -1);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(warnings.empty());

	// A stub evaluator stands in for the DX11 expression machinery:
	// it resolves "2 * $bar" to 16 and records what it was asked about.
	// The host applies the conversion semantics (int saturation,
	// NaN rules) itself.
	host_evaluated.clear();
	host_logged.clear();
	constexpr host::IniHostPolicy policy = {
		.evaluate_expression = IniHostStubEvaluate,
		.warn = IniHostStubWarn,
		.log_debug = IniHostStubLogDebug,
		.log_int = IniHostStubLogInt,
		.log_bool = IniHostStubLogBool,
		.log_float = IniHostStubLogFloat,
		.section_namespace = IniHostStubSectionNamespace,
		.log_info = nullptr,
		.fatal = nullptr,
		.log_narrow_setting = nullptr,
		.warn_narrow_value = nullptr,
	};
	host::SetIniHostPolicy(policy);

	// Expression values are evaluated and converted: int saturates,
	// bool treats non-zero and non-NaN as true, float preserves the value.
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"expr", -1, &found) == 16);
	EXPECT_TRUE(found);
	EXPECT_TRUE(host_evaluated.back() == L"settings/expr=2 * $bar");
	EXPECT_TRUE(host_logged.back() == L"expr=16");

	sections[L"settings"].kv_map[L"bool_expr"] = L"2 * $bar";
	EXPECT_TRUE(host::GetIniBool(sections, L"settings", L"bool_expr", false,
			&found) == true);
	EXPECT_TRUE(found);
	EXPECT_TRUE(host_evaluated.back() == L"settings/bool_expr=2 * $bar");
	EXPECT_TRUE(host_logged.back() == L"bool_expr=1");

	sections[L"settings"].kv_map[L"float_expr"] = L"2 * $bar";
	EXPECT_TRUE(host::GetIniFloat(sections, L"settings", L"float_expr", 0.0f,
			&found) == 16.0f);
	EXPECT_TRUE(found);
	EXPECT_TRUE(host_evaluated.back() == L"settings/float_expr=2 * $bar");

	// A malformed value falls back to the default, the evaluator is told,
	// and the host emits the legacy warning through the injected callback.
	warnings.clear();
	sections[L"settings"].kv_map[L"bad"] = L"not a number";
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"bad", -7, &found) == -7);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(host_evaluated.back() == L"settings/bad=not a number");
	EXPECT_TRUE(warnings.size() == 1);
	EXPECT_TRUE(warnings[0] == L"Unable to parse integer expression for \"bad\": "
			L"\"not a number\"\n - [settings] @ []\n");

	// A value that parsed but could not be statically evaluated warns with the "cannot be statically evaluated" wording instead.
	warnings.clear();
	sections[L"settings"].kv_map[L"uneval"] = L"$undefined_var";
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"uneval", -7, &found) == -7);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(warnings.size() == 1);
	EXPECT_TRUE(warnings[0] == L"integer expression for \"uneval\" cannot be "
			L"statically evaluated: \"$undefined_var\"\n - [settings] @ []\n");

	// An empty value warns without ever reaching the evaluator.
	warnings.clear();
	host_evaluated.clear();
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"empty", -7, &found) == -7);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(host_evaluated.empty());
	EXPECT_TRUE(warnings.size() == 1);
	EXPECT_TRUE(warnings[0] == L"Unable to parse integer value for \"empty\" "
			L"from empty string\n - [settings] @ []\n");

	// With warn=false nothing is reported either:
	// the fallback is the default and no warning fires.
	warnings.clear();
	host_evaluated.clear();
	sections[L"settings"].kv_map[L"quiet"] = L"not a number";
	EXPECT_TRUE(host::GetIniInt(sections, L"settings", L"quiet", -7, &found,
			false) == -7);
	EXPECT_TRUE(!found);
	EXPECT_TRUE(warnings.empty());

	// The keyword shortcuts never reach the evaluator.
	host_evaluated.clear();
	EXPECT_TRUE(host::GetIniBool(sections, L"settings", L"missing", true, &found)
			&& !found);
	EXPECT_TRUE(host_evaluated.empty());

	// GetIniSection logs the miss through the debug callback and still yields an empty vector rather than a failure.
	host_logged.clear();
	IniSectionVector *key_vals = nullptr;
	EXPECT_TRUE(!host::GetIniSection(sections, &key_vals, L"nosuchsection"));
	EXPECT_TRUE(key_vals && key_vals->empty());
	EXPECT_TRUE(host_logged.size() == 1);
	EXPECT_TRUE(host_logged[0] == L"WARNING: GetIniSection() called on a section not "
			L"in the ini_sections map: nosuchsection\n");

	// Restore the default policy so later tests see literal-only behaviour.
	host::SetIniHostPolicy(default_policy);
}

void TestEmptyProgram()
{
	ScriptProgram source;
	ScriptProgram alias;

	EXPECT_TRUE(source.empty());

	source.commands.push_back(std::make_shared<NoopCommand>());
	EXPECT_FALSE(source.empty());

	// A list resolves to its source, so it is empty only when the source is:
	EXPECT_TRUE(alias.SetSourceCommandList(&source));
	EXPECT_FALSE(alias.empty());

	source.commands.clear();
	EXPECT_TRUE(alias.empty());

	// Unlike noop(), a runtime populated list that is empty still has nothing to run:
	source.runtime_populated = true;
	EXPECT_TRUE(alias.empty());
	EXPECT_FALSE(alias.noop());
}

}

int main()
{
	TestIniParsing();
	TestIniProgram();
	TestBareCommands();
	TestConditionalBranches();
	TestVariableLookup();
	TestCommandRegistry();
	TestRuntime();
	TestExpressionLiterals();
	TestIniHost();
	TestEmptyProgram();
}
