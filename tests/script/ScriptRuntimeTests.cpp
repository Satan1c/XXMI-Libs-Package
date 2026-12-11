#include "../../Script/Commands/CommandRegistry.h"
#include "../../Script/Commands/FlowControl.h"
#include "../../Script/Expressions/ExpressionParser.h"
#include "../../Script/Host/IniHost.h"
#include "../../Script/Ini/IniParser.h"
#include "../../Script/Ini/IniProgram.h"
#include "../../Script/Runtime/ExecutionContext.h"
#include "../../Script/Runtime/ScriptProgram.h"
#include "../../Script/Runtime/ScriptRuntime.h"
#include "../../Graphics/Common/GraphicsBackend.h"
#include "../../Graphics/DirectX12/D3D12ScriptBackend.h"
#include "../../Graphics/Vulkan/VulkanScriptBackend.h"

#include <cassert>
#include <cmath>
#include <limits>
#include <sstream>

using namespace xxmi;

namespace {

// Stand-in backend proving register/find round-trips and that a miss is an
// explicit nullptr the caller must handle - never a silent fallback.
class ProbeBackend final : public GraphicsBackend {
public:
	GraphicsApi api() const override { return GraphicsApi::Vulkan; }
	const wchar_t *name() const override { return L"Probe"; }
	void run_script(void *, void *) override {}
};

std::vector<std::wstring> warnings;

// CommandParser is a function pointer, so parser-table lambdas cannot capture;
// hits are recorded here instead.
std::vector<int> host_hits;

// The IniHostPolicy callbacks are function pointers too, so the stub
// evaluator's records live here as well.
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

	// The stub never warns itself; the host formats the diagnostic from
	// `parsed` and the type name. A value that parsed but could not be
	// evaluated sets parsed; a parse failure leaves it false.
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

void IniHostStubLogInt(const wchar_t *key, int value)
{
	host_logged.push_back(std::wstring(key) + L"=" + std::to_wstring(value));
}

void IniHostStubLogBool(const wchar_t *key, bool value)
{
	host_logged.push_back(std::wstring(key) + L"=" + (value ? L"1" : L"0"));
}

void IniHostStubLogFloat(const wchar_t *key, float value)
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
		[](const std::wstring *section, const std::wstring *source, std::wstring *out) {
			if (!IsCommandList(section->c_str()))
				return false;

			*out = L"CommandList\\" + *source + L"\\" + section->substr(11);
			return true;
		},
		IsCommandList,
		IsSettings,
		IsCommandList,
		[](const wchar_t *, const wchar_t *) { return false; },
		[](std::wstring *line, std::wstring *source) {
			if (*line == L"condition = 0")
				return false;
			if (*line == L"namespace = renamed")
				*source = L"renamed";
			return true;
		},
		[](const std::wstring &message) { warnings.push_back(message); },
	};

	IniSections sections;
	std::wistringstream main(L"[Settings]\nkey = first; inline\nKEY = second\n"
			L"[CommandListMain]\nif 1\nrun = first\nrun = second\nendif\n");
	ParseIniStream(sections, main, nullptr, policy);
	assert(sections.at(L"settings").kv_map.at(L"KEY") == L"first; inline");
	assert(sections.at(L"Settings").kv_vec.size() == 2);
	const auto &commands = sections.at(L"commandlistmain").kv_vec;
	assert(commands.size() == 4 && commands.front().raw_line == L"if 1");
	assert(commands[1].second == L"first" && commands[2].second == L"second");
	assert(warnings == std::vector<std::wstring>{L"Duplicate key found: KEY\n - [Settings] @ []\n"});

	const std::wstring source = L"source";
	std::wistringstream included(L"namespace = renamed\n[Settings]\nkey = included\n"
			L"[CommandListMod]\nrun = included\n");
	ParseIniStream(sections, included, &source, policy);
	assert(sections.at(L"settings").kv_map.at(L"key") == L"included");
	const auto &section = sections.at(L"CommandList\\renamed\\Mod");
	assert(section.ini_namespace == L"renamed" && section.ini_path == L"source");
	assert(section.kv_vec.front().ini_namespace == L"renamed");

	std::wistringstream excluded(L"condition = 0\n[Settings]\nkey = ignored\n");
	ParseIniStream(sections, excluded, &source, policy);
	assert(sections.at(L"settings").kv_map.at(L"key") == L"included");
	assert(warnings.size() == 1);
}

void TestIniProgram()
{
	IniSectionVector entries;
	const auto add = [&](std::wstring key, std::wstring value, std::wstring text,
			const std::wstring &source = L"mod") {
		entries.emplace_back(key, value, text, source);
	};
	add(L"Mode", L"First", L"Mode = First");
	add(L"MODE", L"Second", L"MODE = Second");
	add(L"pre RUN", L"First", L"pre RUN = First");
	add(L"Post run", L"Second", L"Post run = Second");
	add(L"Run", L"without phase", L"Run = without phase");
	add(L"Unknown", L"No", L"Unknown = No");
	add(L"Unknown", L"No", L"Unknown = No", L"user");
	const wchar_t *const whitelist[] = {L"mode", nullptr};
	ScriptProgram pre, post;
	int parsed = 0;
	warnings.clear();

	CompileIniProgram(L"Test", entries, pre, &post, whitelist, L"user",
		[&](const IniCommandLine &line) {
			assert(std::wstring_view(line.section) == L"Test");
			assert(line.pre == &pre && line.post == &post);
			assert(pre.scope && pre.scope == post.scope);
			assert(!pre.post && post.post);
			if (std::wstring_view(line.key) != L"run")
				return false;

			if (parsed == 0) {
				assert(line.explicit_destination == &pre && line.destination == &pre);
				assert(*line.value == L"first" && *line.raw == L"pre run = first");
			} else if (parsed == 1) {
				assert(line.explicit_destination == &post && line.destination == &post);
				assert(*line.value == L"second");
			} else {
				assert(line.explicit_destination == nullptr && line.destination == &pre);
			}
			++parsed;
			return true;
		},
		[](const std::wstring &message) { warnings.push_back(message); });

	assert(parsed == 3 && pre.scope == nullptr && post.scope == nullptr);
	assert(warnings.size() == 2);
	assert(warnings[0] == L"Duplicate non-command list key found: mode\n - [Test]\n");
	assert(warnings[1] == L"Unrecognised entry: unknown = no\n - [Test] @ [mod]\n");
}

struct NoopCommand : ScriptCommand {
	void run(ExecutionContext &) override {}
};

struct TestConditional : NoopCommand, ConditionalBranches {
	explicit TestConditional(bool else_if = false) : ConditionalBranches(else_if) {}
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

	assert(CloseConditionalBranches(pre, false));
	assert(CloseConditionalBranches(post, true));
	assert(outer->pre_finalised && outer->post_finalised && outer->has_nested_else_if);
	assert(pre.commands.size() == 1 && post.commands.size() == 1);
	assert(outer->false_commands_pre->commands == ScriptProgram::Commands{inner});
	assert(outer->false_commands_post->commands == ScriptProgram::Commands{inner});
	assert(inner->true_commands_pre->commands == ScriptProgram::Commands{body});
	assert(inner->false_commands_pre->commands == ScriptProgram::Commands{fallback});
	assert(inner->true_commands_post->commands == ScriptProgram::Commands{fallback});
	assert(inner->false_commands_post->commands.empty());
	assert(!CloseConditionalBranches(pre, false));
}

void TestVariableLookup()
{
	const std::wstring source = L"Mods\\Example";
	const std::wstring empty;
	assert(valid_variable_name(L"$variable_1"));
	assert(!valid_variable_name(L"$1variable"));

	auto name = get_namespaced_var_name_lower(L"$value", &source);
	assert(name == L"$\\mods\\example\\value");
	command_list_globals.try_emplace(L"$value", L"$value", 1, VariableFlags::GLOBAL);
	command_list_globals.try_emplace(name, name, 2, VariableFlags::GLOBAL);

	ScriptVariable *value = nullptr;
	assert(find_global_variable(L"$VALUE", &source, &value) && value->fval == 2);
	assert(find_global_variable(L"$VALUE", &empty, &value) && value->fval == 1);

	command_list_globals.erase(name);
	assert(find_global_variable(L"$VALUE", &source, &value) && value->fval == 1);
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
		[](const IniCommandLine &) { assert(false); return true; },
	};

	assert(ParseScriptCommand(line, parsers));
	assert(value == L"input first second");
}

struct RecordCommand : ScriptCommand {
	std::vector<int> &calls;
	GraphicsApi api;
	bool abort;

	RecordCommand(std::vector<int> &calls, GraphicsApi api, bool abort = false) :
		calls(calls), api(api), abort(abort)
	{}

	void run(ExecutionContext &context) override
	{
		assert(context.event.api == api);
		assert(context.event.type == GraphicsEventType::Draw);
		assert(context.event.draw && context.event.draw->VertexCount == 3);
		calls.push_back(context.recursion);
		context.aborted = abort;
	}
};

struct Observer : ScriptRunObserver {
	std::string order;
	bool ProfileCommands() const override { return true; }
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

	assert(destination.SetSourceCommandList(&source));
	assert(!source.SetSourceCommandList(&destination));
	assert(&BranchForPhase(context, source, destination) == &source);
	context.post = true;
	assert(&BranchForPhase(context, source, destination) == &destination);

	Observer observer;
	RunScriptProgram(destination, context, true, &observer);
	assert(calls == std::vector<int>{1});
	assert(observer.order == "{+-}");
	assert(context.aborted && context.recursion == 0);

	context.aborted = false;
	context.recursion = 257;
	RunScriptProgram(destination, context, true, &observer);
	assert(calls.size() == 1 && observer.order == "{+-}!");

	d3d12::ScriptContext dx12(GraphicsEventType::Draw, &draw, nullptr, nullptr, false);
	ScriptProgram program;
	program.commands.push_back(std::make_shared<RecordCommand>(calls, GraphicsApi::DirectX12));
	d3d12::RunScript(program, dx12);
	assert(calls.size() == 2 && dx12.recursion == 0);
}

void TestExpressionLiterals()
{
	float value;
	std::size_t length;
	assert(ParseFloatToken(L"0b101+4", value, length) && value == 5 && length == 5);
	assert(ParseFloatToken(L"+.5*2", value, length) && value == 0.5f && length == 3);
	assert(ParseFloatToken(L"-1e999", value, length) && std::isinf(value) && std::signbit(value));
	assert(ParseFloatToken(L"-1e-999", value, length) && value == 0 && std::signbit(value));
	assert(!ParseFloatToken(L"not-a-number", value, length));
	assert(TryParseFloatLiteral(L"", value) && value == 0);
	assert(TryParseFloatLiteral(L"0x1p3", value) && value == 8);
	assert(!TryParseFloatLiteral(L"1+2", value));
	int integer;
	assert(TryParseIntLiteral(L"  +32", integer) && integer == 32);
	assert(TryParseIntLiteral(L"999999999999999999999", integer) && integer == std::numeric_limits<int>::max());
	assert(TryParseIntLiteral(L"-999999999999999999999", integer) && integer == std::numeric_limits<int>::min());
	assert(!TryParseIntLiteral(L"1.1", integer));
	std::uint64_t hash;
	assert(ParseHashToken(L"0x1abc", hash, length) && hash == 0x1abc && length == 6);
	assert(!ParseHashToken(L"0x10000000000000000", hash, length));
}

void TestBackendRegistry()
{
	// 3.3's static registrar already put the real D3D12 backend in.
	const GraphicsBackend *dx12 = BackendRegistry::find(GraphicsApi::DirectX12);
	assert(dx12 != nullptr);
	assert(std::wstring_view(dx12->name()) == L"D3D12");

	ProbeBackend probe;
	BackendRegistry::register_backend(&probe);
	assert(BackendRegistry::find(GraphicsApi::Vulkan) == &probe);

	// A miss is an explicit nullptr - the caller logs and disables, never falls back.
	assert(BackendRegistry::find(static_cast<GraphicsApi>(99)) == nullptr);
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

	const IniCommandLine line = {
		L"CommandListMain", L"run", nullptr, nullptr, nullptr, nullptr,
		nullptr, nullptr, nullptr,
	};
	assert(host::ParseCommandListLine(line, table));
	assert(!host::ParseCommandListLine(
			{L"CommandListMain", L"other", nullptr, nullptr, nullptr,
			 nullptr, nullptr, nullptr, nullptr}, table));
	assert(host_hits.size() == 1);

	// Settings getters over a hand-built section. GetIniInt/Bool/Float read
	// kv_map (case-insensitive); GetIniSection hands out kv_vec.
	IniSections sections;
	sections[L"settings"].kv_map[L"count"] = L"42";
	std::wstring key = L"count", val = L"42", raw = L"count = 42";
	sections[L"settings"].kv_vec.push_back(IniLine(key, val, raw, key));

	bool found = false;
	assert(host::GetIniInt(sections, L"settings", L"count", 0, &found) == 42);
	assert(found);
	assert(host::GetIniBool(sections, L"Settings", L"missing", true, &found)
			&& !found);
	assert(host::GetIniSection(sections, nullptr, L"missing") == false);

	// Without a policy, a non-literal value silently falls back to the
	// default and nothing is logged.
	const host::IniHostPolicy default_policy{};
	host::SetIniHostPolicy(default_policy);

	warnings.clear();
	sections[L"settings"].kv_map[L"expr"] = L"2 * $bar";
	sections[L"settings"].kv_map[L"empty"] = L"";
	assert(host::GetIniInt(sections, L"settings", L"expr", -1, &found) == -1);
	assert(!found);
	assert(warnings.empty());
	assert(host::GetIniInt(sections, L"settings", L"empty", -1, &found) == -1);
	assert(!found);
	assert(warnings.empty());

	// A stub evaluator stands in for the DX11 expression machinery: it
	// resolves "2 * $bar" to 16 and records what it was asked about. The
	// host applies the conversion semantics (int saturation, NaN rules)
	// itself.
	host_evaluated.clear();
	host_logged.clear();
	const host::IniHostPolicy policy = {
		IniHostStubEvaluate,
		IniHostStubWarn,
		IniHostStubLogDebug,
		IniHostStubLogInt,
		IniHostStubLogBool,
		IniHostStubLogFloat,
		IniHostStubSectionNamespace,
	};
	host::SetIniHostPolicy(policy);

	// Expression values are evaluated and converted: int saturates, bool
	// treats non-zero and non-NaN as true, float preserves the value.
	assert(host::GetIniInt(sections, L"settings", L"expr", -1, &found) == 16);
	assert(found);
	assert(host_evaluated.back() == L"settings/expr=2 * $bar");
	assert(host_logged.back() == L"expr=16");

	sections[L"settings"].kv_map[L"bool_expr"] = L"2 * $bar";
	assert(host::GetIniBool(sections, L"settings", L"bool_expr", false,
			&found) == true);
	assert(found);
	assert(host_evaluated.back() == L"settings/bool_expr=2 * $bar");
	assert(host_logged.back() == L"bool_expr=1");

	sections[L"settings"].kv_map[L"float_expr"] = L"2 * $bar";
	assert(host::GetIniFloat(sections, L"settings", L"float_expr", 0.0f,
			&found) == 16.0f);
	assert(found);
	assert(host_evaluated.back() == L"settings/float_expr=2 * $bar");

	// A malformed value falls back to the default, the evaluator is told,
	// and the host emits the legacy warning through the injected callback.
	warnings.clear();
	sections[L"settings"].kv_map[L"bad"] = L"not a number";
	assert(host::GetIniInt(sections, L"settings", L"bad", -7, &found) == -7);
	assert(!found);
	assert(host_evaluated.back() == L"settings/bad=not a number");
	assert(warnings.size() == 1);
	assert(warnings[0] == L"Unable to parse integer expression for \"bad\": "
			L"\"not a number\"\n - [settings] @ []\n");

	// A value that parsed but could not be statically evaluated warns with
	// the "cannot be statically evaluated" wording instead.
	warnings.clear();
	sections[L"settings"].kv_map[L"uneval"] = L"$undefined_var";
	assert(host::GetIniInt(sections, L"settings", L"uneval", -7, &found) == -7);
	assert(!found);
	assert(warnings.size() == 1);
	assert(warnings[0] == L"integer expression for \"uneval\" cannot be "
			L"statically evaluated: \"$undefined_var\"\n - [settings] @ []\n");

	// An empty value warns without ever reaching the evaluator.
	warnings.clear();
	host_evaluated.clear();
	assert(host::GetIniInt(sections, L"settings", L"empty", -7, &found) == -7);
	assert(!found);
	assert(host_evaluated.empty());
	assert(warnings.size() == 1);
	assert(warnings[0] == L"Unable to parse integer value for \"empty\" "
			L"from empty string\n - [settings] @ []\n");

	// With warn=false nothing is reported either: the fallback is the
	// default and no warning fires.
	warnings.clear();
	host_evaluated.clear();
	sections[L"settings"].kv_map[L"quiet"] = L"not a number";
	assert(host::GetIniInt(sections, L"settings", L"quiet", -7, &found,
			false) == -7);
	assert(!found);
	assert(warnings.empty());

	// The keyword shortcuts never reach the evaluator.
	host_evaluated.clear();
	assert(host::GetIniBool(sections, L"settings", L"missing", true, &found)
			&& !found);
	assert(host_evaluated.empty());

	// GetIniSection logs the miss through the debug callback and still
	// yields an empty vector rather than a failure.
	host_logged.clear();
	IniSectionVector *key_vals = nullptr;
	assert(!host::GetIniSection(sections, &key_vals, L"nosuchsection"));
	assert(key_vals && key_vals->empty());
	assert(host_logged.size() == 1);
	assert(host_logged[0] == L"WARNING: GetIniSection() called on a section not "
			L"in the ini_sections map: nosuchsection\n");

	// Restore the default policy so later tests see literal-only behaviour.
	host::SetIniHostPolicy(default_policy);
}

}

int main()
{
	TestIniParsing();
	TestIniProgram();
	TestConditionalBranches();
	TestVariableLookup();
	TestCommandRegistry();
	TestRuntime();
	TestExpressionLiterals();
	TestBackendRegistry();
	TestIniHost();
}
