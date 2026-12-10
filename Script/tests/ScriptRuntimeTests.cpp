#include "../Commands/CommandRegistry.h"
#include "../Commands/FlowControl.h"
#include "../Expressions/ExpressionParser.h"
#include "../Ini/IniParser.h"
#include "../Runtime/ExecutionContext.h"
#include "../Runtime/ScriptProgram.h"
#include "../Runtime/ScriptRuntime.h"
#include "../../Graphics/DirectX12/D3D12ScriptBackend.h"
#include "../../Graphics/Vulkan/VulkanScriptBackend.h"

#include <cassert>
#include <cmath>
#include <sstream>

using namespace xxmi;

namespace {

std::vector<std::wstring> warnings;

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
	std::uint64_t hash;
	assert(ParseHashToken(L"0x1abc", hash, length) && hash == 0x1abc && length == 6);
	assert(!ParseHashToken(L"0x10000000000000000", hash, length));
}

}

int main()
{
	TestIniParsing();
	TestCommandRegistry();
	TestRuntime();
	TestExpressionLiterals();
}
