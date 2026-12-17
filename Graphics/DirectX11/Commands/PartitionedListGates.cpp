#include "PartitionedListGates.h"

#include "CommandList.h"
#include "SectionLoadGate.h"
#include "../D3D11ScriptBackend.h"
#include "../globals.h"
#include "../../../Core/Runtime/RuntimeBackend.h"
#include "../../../Core/Runtime/ScriptRuntime.h"

#include <cwchar>
#include <memory>
#include <unordered_map>
#include <unordered_set>

namespace {

typedef std::unordered_map<std::wstring, std::shared_ptr<SectionLoadGate>> NamespaceGates;

// The ini file each top-level command of a global list came from.
// Cleared once the gates are built: the commands may be freed after that.
std::unordered_map<const xxmi::ScriptCommand*, std::wstring> command_namespaces;

const wchar_t *const partitioned_lists[] = {
	L"Constants",
	L"Present",
	L"ClearRenderTargetView",
	L"ClearDepthStencilView",
	L"ClearUnorderedAccessViewUint",
	L"ClearUnorderedAccessViewFloat",
};

bool IsPartitionedList(const wchar_t *list_id)
{
	for (const wchar_t *id : partitioned_lists) {
		if (!wcscmp(id, list_id))
			return true;
	}
	return false;
}

const std::wstring &NamespaceOf(const std::shared_ptr<xxmi::ScriptCommand> &command)
{
	static const std::wstring unrecorded;

	auto it = command_namespaces.find(command.get());
	return it == command_namespaces.end() ? unrecorded : it->second;
}

// Retried each frame until it has run once, as [Constants] does in sync mode.
// Only the parts that were held back run again.
unsigned pending_constants_blocks = 0;
bool retrying_constants = false;

// A run of consecutive top-level commands from one ini file.
class GatedBlockCommand : public xxmi::ScriptCommand {
public:
	GatedBlockCommand(const xxmi::ScriptProgram &list, std::shared_ptr<SectionLoadGate> gate, bool one_shot) :
		gate(std::move(gate)),
		one_shot(one_shot)
	{
		block.ini_section = list.ini_section;
		block.post = list.post;
	}

	xxmi::ScriptProgram block;

	void run(xxmi::ExecutionContext &context) override
	{
		if (one_shot && retrying_constants && !deferred)
			return;

		if (gate && !gate->Allows(context, block.post)) {
			Defer();
			return;
		}

		Release();
		xxmi::RunScriptProgram(block, context, false, xxmi::ScriptObserver());
	}

private:
	std::shared_ptr<SectionLoadGate> gate;
	bool one_shot;
	bool deferred = false;

	void Defer()
	{
		if (!one_shot || deferred)
			return;

		deferred = true;
		pending_constants_blocks++;
	}

	void Release()
	{
		if (!deferred)
			return;

		deferred = false;
		pending_constants_blocks--;
	}
};

// The gate of each ini file's part of a global list pair; its pre and post parts share one.
NamespaceGates BuildNamespaceGates(const std::wstring &list_name, xxmi::ScriptProgram &pre, xxmi::ScriptProgram &post)
{
	std::unordered_map<std::wstring, SectionResourceCollector> collectors;
	std::unordered_set<std::wstring> has_pre;

	for (auto &command : pre.commands) {
		const std::wstring &ini_namespace = NamespaceOf(command);
		collectors[ini_namespace].AddCommand(*command);
		has_pre.insert(ini_namespace);
	}
	for (auto &command : post.commands)
		collectors[NamespaceOf(command)].AddCommand(*command);

	NamespaceGates gates;
	for (auto &entry : collectors) {
		auto gate = MakeSectionLoadGate(list_name + L" " + entry.first, entry.second, has_pre.count(entry.first) != 0);
		if (gate)
			gates[entry.first] = gate;
	}

	return gates;
}

void WrapNamespaceRuns(xxmi::ScriptProgram &program, const NamespaceGates &gates, bool one_shot)
{
	xxmi::ScriptProgram::Commands wrapped;
	size_t first = 0;

	while (first < program.commands.size()) {
		const std::wstring &ini_namespace = NamespaceOf(program.commands[first]);
		size_t end = first + 1;
		while (end < program.commands.size() && NamespaceOf(program.commands[end]) == ini_namespace)
			end++;

		auto found = gates.find(ini_namespace);
		std::shared_ptr<SectionLoadGate> gate = found == gates.end() ? nullptr : found->second;

		if (gate || one_shot) {
			auto block = std::make_shared<GatedBlockCommand>(program, gate, one_shot);
			block->block.commands.assign(program.commands.begin() + first, program.commands.begin() + end);
			block->ini_line = program.commands[first]->ini_line;
			wrapped.push_back(block);
		} else {
			wrapped.insert(wrapped.end(), program.commands.begin() + first, program.commands.begin() + end);
		}

		first = end;
	}

	program.commands = std::move(wrapped);
}

void GatePartitionedList(const std::wstring &list_name, xxmi::ScriptProgram &pre, xxmi::ScriptProgram &post, bool one_shot)
{
	NamespaceGates gates = BuildNamespaceGates(list_name, pre, post);

	// Nothing to hold back: the list stays as parsed, so that it costs nothing extra:
	if (gates.empty())
		return;

	WrapNamespaceRuns(pre, gates, one_shot);
	WrapNamespaceRuns(post, gates, one_shot);
}

void GatePartitionedLists()
{
	auto &runtime = G->runtime_d3d11;

	GatePartitionedList(L"[Constants]", runtime.constants_command_list, runtime.post_constants_command_list, true);
	GatePartitionedList(L"[Present]", runtime.present_command_list, runtime.post_present_command_list, false);
	GatePartitionedList(L"[ClearRenderTargetView]", runtime.clear_rtv_command_list, runtime.post_clear_rtv_command_list, false);
	GatePartitionedList(L"[ClearDepthStencilView]", runtime.clear_dsv_command_list, runtime.post_clear_dsv_command_list, false);
	GatePartitionedList(L"[ClearUnorderedAccessViewUint]", runtime.clear_uav_uint_command_list, runtime.post_clear_uav_uint_command_list, false);
	GatePartitionedList(L"[ClearUnorderedAccessViewFloat]", runtime.clear_uav_float_command_list, runtime.post_clear_uav_float_command_list, false);
}

}

void BuildPartitionedListGates()
{
	pending_constants_blocks = 0;

	if (G->resources.async_resource_load)
		GatePartitionedLists();

	command_namespaces.clear();
}

CommandNamespaceRecorder::CommandNamespaceRecorder(const wchar_t *list_id, xxmi::ScriptProgram *pre, xxmi::ScriptProgram *post) :
	pre(pre),
	post(post),
	active(G->resources.async_resource_load && IsPartitionedList(list_id))
{
	if (!active)
		return;

	pre_count = pre->commands.size();
	post_count = post ? post->commands.size() : 0;
}

void CommandNamespaceRecorder::Record(const std::wstring &ini_namespace)
{
	if (!active)
		return;

	for (size_t i = pre_count; i < pre->commands.size(); i++)
		command_namespaces[pre->commands[i].get()] = ini_namespace;

	if (!post)
		return;

	for (size_t i = post_count; i < post->commands.size(); i++)
		command_namespaces[post->commands[i].get()] = ini_namespace;
}

void RetryPendingConstants(xxmi::d3d11::D3D11Device *device, xxmi::d3d11::D3D11Context *context)
{
	if (!pending_constants_blocks)
		return;

	auto &runtime = G->runtime_d3d11;

	retrying_constants = true;
	RunCommandList(device, context, &runtime.constants_command_list, nullptr, false);
	G->config.user_config_dirty = false;
	RunCommandList(device, context, &runtime.post_constants_command_list, nullptr, true);
	retrying_constants = false;
}
