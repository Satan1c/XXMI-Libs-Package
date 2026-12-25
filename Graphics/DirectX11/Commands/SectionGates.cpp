#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Graphics/DirectX11/globals.h"
#include <atomic>
#include "Core/Commands/ScriptCommands.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Core/ShaderText.h"
#include "Core/Runtime/ScriptRuntime.h"
#include <cwchar>
#include <memory>
#include <unordered_map>
#include <unordered_set>

// Starts at 1 so that a gate's ready_generation of 0 means "not ready".
static std::atomic<unsigned> load_gate_generation{1};
static std::atomic<ID3D11Device*> load_gate_device{nullptr};

void BumpLoadGateGeneration()
{
	load_gate_generation++;
}

void SetLoadGateDevice(ID3D11Device *device)
{
	load_gate_device = device;
}

SectionLoadGate::SectionLoadGate(std::wstring name, std::vector<SectionResource> resources, const bool has_pre) :
	PairedLoadGate(has_pre),
	name(std::move(name)),
	resources(std::move(resources))
{}

bool SectionLoadGate::IsReady(xxmi::ExecutionContext &context)
{
	return Ready(dynamic_cast<CommandListState*>(&context));
}

bool SectionLoadGate::Ready(CommandListState *state)
{
	if (ready_generation == load_gate_generation)
		return true;

	const size_t pending = AdvanceLoads(state);
	if (pending) {
		LogHold(pending);
		return false;
	}

	ready_generation = load_gate_generation.load();
	return true;
}

size_t SectionLoadGate::AdvanceLoads(CommandListState *state)
{
	size_t pending = 0;
	ID3D11Device *device = load_gate_device;

	// Every resource is advanced, not just the first pending one, so that all the reads start together:
	for (const SectionResource &entry : resources) {
		D3D11_BIND_FLAG bind_flags = static_cast<D3D11_BIND_FLAG>(0);
		D3D11_RESOURCE_MISC_FLAG misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(0);

		// The gate creates the resource, so it needs the flags a first use would have given it.
		// A texture override's "this" is the slot it matched, which only the state knows:
		entry.UnionFlags(state, &bind_flags, &misc_flags);

		if (!entry.resource->AdvanceFileLoad(device, bind_flags, misc_flags))
			pending++;
	}

	return pending;
}

void SectionLoadGate::LogHold(const size_t pending)
{
	if (logged.exchange(true))
		return;

	LogInfoW(L"Holding [%s] until %zu custom resource file(s) finish loading\n", name.c_str(), pending);
}

std::shared_ptr<SectionLoadGate> MakeSectionLoadGate(const std::wstring &name, SectionResourceCollector &collector, const bool has_pre)
{
	std::vector<SectionResource> resources = collector.Take();

	if (resources.empty())
		return nullptr;

	return std::make_shared<SectionLoadGate>(name, std::move(resources), has_pre);
}

void SectionResource::UnionFlags(CommandListState *state, D3D11_BIND_FLAG *bind_flags, D3D11_RESOURCE_MISC_FLAG *misc_flags) const
{
	for (ResourceCopyTarget *destination : destinations) {
		D3D11_RESOURCE_MISC_FLAG misc = static_cast<D3D11_RESOURCE_MISC_FLAG>(0);
		const D3D11_BIND_FLAG bind = destination->BindFlags(state, &misc);

		*bind_flags = static_cast<D3D11_BIND_FLAG>(*bind_flags | bind);
		*misc_flags = static_cast<D3D11_RESOURCE_MISC_FLAG>(*misc_flags | misc);
	}
}

namespace {

bool IsReference(const ResourceCopyOptions options)
{
	return (options & ResourceCopyOptions::REFERENCE) != 0;
}

// A dynamic pool index (PoolFoo[$i]) picks its element at run time, so only a resource named directly is known here.
CustomResource *StaticFileResource(ResourceCopyTarget &target)
{
	if (target.spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE || target.pool_dynamic_index_expression)
		return nullptr;

	CustomResource *resource = target.GetCustomResource(nullptr, true);

	return resource && !resource->ini_desc.filename.empty() ? resource : nullptr;
}

}

void SectionResourceCollector::AddProgram(xxmi::ScriptProgram &program)
{
	xxmi::ScriptProgram *resolved = program.ResolveCommandList();

	// Command lists may run each other in a cycle:
	if (!visited.insert(resolved).second)
		return;

	for (const auto &command : resolved->commands)
		AddCommand(*command);
}

void SectionResourceCollector::AddCommand(xxmi::ScriptCommand &command)
{
	// Checked before its base class, which it derives from: it always takes its destination's flags.
	if (auto *filter = dynamic_cast<SlotFilterOperation*>(&command))
		return AddCopy(filter->src, filter->dst, true);

	if (auto *copy = dynamic_cast<ResourceCopyOperation*>(&command))
		return AddCopy(copy->src, copy->dst, IsReference(copy->options));

	if (auto *copy = dynamic_cast<SlotRangeCopyOperation*>(&command))
		return AddCopy(copy->src, copy->dst, IsReference(copy->options) || !copy->UsesSlotOps());

	// The elements of a pool range are picked at run time, so it adds nothing:
	if (auto *copy = dynamic_cast<PoolRangeCopyOperation*>(&command))
		return AddTargets({&copy->src});

	if (auto *layout = dynamic_cast<LayoutElementOperation*>(&command))
		return AddTargets({&layout->dst});

	if (auto *draw = dynamic_cast<DrawCommand*>(&command))
		return AddTargets({&draw->indirect_buffer});

	if (auto *store = dynamic_cast<StoreCommandBase*>(&command))
		return AddTargets({&store->src});

	if (auto *clear = dynamic_cast<ClearViewCommand*>(&command))
		return AddTargets({&clear->target});

	if (auto *dump = dynamic_cast<FrameAnalysisDumpCommand*>(&command))
		return AddTargets({&dump->target});

	AddNestedPrograms(command);
}

std::vector<SectionResource> SectionResourceCollector::Take()
{
	return std::move(resources);
}

SectionResource &SectionResourceCollector::Entry(CustomResource *resource)
{
	const auto inserted = indices.emplace(resource, resources.size());

	if (inserted.second)
		resources.push_back({resource, {}});

	return resources[inserted.first->second];
}

void SectionResourceCollector::AddTarget(ResourceCopyTarget &target, ResourceCopyTarget *flags_from)
{
	CustomResource *resource = StaticFileResource(target);

	if (!resource)
		return;

	SectionResource &entry = Entry(resource);

	if (flags_from)
		entry.destinations.push_back(flags_from);
}

void SectionResourceCollector::AddTargets(const std::initializer_list<ResourceCopyTarget*> targets)
{
	for (ResourceCopyTarget *target : targets)
		AddTarget(*target);
}

// GetResource() only gets the destination for a reference copy:
// any other copy substantiates its source with no flags.
// The destination is never substantiated at the assignment, so it is not loaded here.
void SectionResourceCollector::AddCopy(ResourceCopyTarget &src, ResourceCopyTarget &dst, const bool src_takes_dst_flags)
{
	AddTarget(src, src_takes_dst_flags ? &dst : nullptr);
}

void SectionResourceCollector::AddBranch(const std::shared_ptr<xxmi::ScriptProgram> &branch)
{
	if (branch)
		AddProgram(*branch);
}

void SectionResourceCollector::AddNestedPrograms(xxmi::ScriptCommand &command)
{
	if (auto *run = dynamic_cast<xxmi::RunExplicitCommandList*>(&command)) {
		if (run->command_list_section) {
			AddProgram(run->command_list_section->command_list);
			AddProgram(run->command_list_section->post_command_list);
		}
	} else if (const auto *link = dynamic_cast<xxmi::RunLinkedCommandList*>(&command)) {
		AddProgram(*link->link);
	} else if (auto *shader = dynamic_cast<RunCustomShaderCommand*>(&command)) {
		if (shader->custom_shader) {
			AddProgram(shader->custom_shader->command_list);
			AddProgram(shader->custom_shader->post_command_list);
		}
	} else if (const auto *branches = dynamic_cast<xxmi::IfCommand*>(&command)) {
		AddBranch(branches->true_commands_pre);
		AddBranch(branches->true_commands_post);
		AddBranch(branches->false_commands_pre);
		AddBranch(branches->false_commands_post);
	}
}

namespace {

// A command's own gate is checked by the program it runs from,
// so a gate set by an earlier section is kept: the commands are the same.
void AttachGate(xxmi::ScriptProgram &program, const std::shared_ptr<SectionLoadGate> &gate)
{
	xxmi::ScriptProgram *resolved = program.ResolveCommandList();

	if (!resolved->load_gate)
		resolved->load_gate = gate;
}

void GateSection(const std::wstring &name, xxmi::ScriptProgram &pre, xxmi::ScriptProgram &post)
{
	if (pre.ResolveCommandList()->load_gate || post.ResolveCommandList()->load_gate)
		return;

	SectionResourceCollector collector;
	collector.AddProgram(pre);
	collector.AddProgram(post);

	const auto gate = MakeSectionLoadGate(name, collector, !pre.ResolveCommandList()->commands.empty());
	if (!gate)
		return;

	AttachGate(pre, gate);
	AttachGate(post, gate);
}

void GateExplicitSections()
{
	for (auto &entry : explicitCommandListSections)
		GateSection(entry.first, entry.second.command_list, entry.second.post_command_list);
}

void GateShaderOverrides()
{
	for (auto &entry : G->shaders_d3d11.mShaderOverrideMap) {
		ShaderOverride &shader_override = entry.second;
		GateSection(shader_override.first_ini_section, shader_override.command_list, shader_override.post_command_list);
	}
}

// The ShaderOverrides a group creates for its matches only link to the group's lists, so gating the group covers them.
void GateShaderRegexGroups()
{
	for (auto &entry : shader_regex_groups) {
		ShaderRegexGroup &group = entry.second;
		GateSection(group.ini_section, group.command_list, group.post_command_list);
	}
}

void GateTextureOverride(TextureOverride &texture_override)
{
	GateSection(texture_override.ini_section, texture_override.command_list, texture_override.post_command_list);
}

void GateTextureOverrides()
{
	for (auto &entry : G->shaders_d3d11.mTextureOverrideMap) {
		for (TextureOverride &texture_override : entry.second)
			GateTextureOverride(texture_override);
	}

	for (auto &fuzzy : G->shaders_d3d11.mFuzzyTextureOverrides)
		GateTextureOverride(*fuzzy->texture_override);
}

}

void BuildSectionLoadGates()
{
	if (G->resources.async_resource_load) {
		GateExplicitSections();
		GateShaderOverrides();
		GateShaderRegexGroups();
		GateTextureOverrides();
	}

	BuildPartitionedListGates();
}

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

	const auto it = command_namespaces.find(command.get());
	return it == command_namespaces.end() ? unrecorded : it->second;
}

// Retried each frame until it has run once, as [Constants] does in sync mode.
// Only the parts that were held back run again.
xxmi::DeferredBlockCount pending_constants_blocks;
// Per thread: another device's [Constants] run must not be taken for the retry.
thread_local bool retrying_constants = false;

// A run of consecutive top-level commands from one ini file.
class GatedBlockCommand : public xxmi::ScriptCommand {
public:
	GatedBlockCommand(const xxmi::ScriptProgram &list, std::shared_ptr<SectionLoadGate> gate, const bool one_shot) :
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
		pending_constants_blocks.add();
	}

	void Release()
	{
		if (!deferred)
			return;

		deferred = false;
		pending_constants_blocks.remove();
	}
};

// The gate of each ini file's part of a global list pair; its pre and post parts share one.
NamespaceGates BuildNamespaceGates(const std::wstring &list_name, const xxmi::ScriptProgram &pre, const xxmi::ScriptProgram &post)
{
	std::unordered_map<std::wstring, SectionResourceCollector> collectors;
	std::unordered_set<std::wstring> has_pre;

	for (const auto &command : pre.commands) {
		const std::wstring &ini_namespace = NamespaceOf(command);
		collectors[ini_namespace].AddCommand(*command);
		has_pre.insert(ini_namespace);
	}
	for (const auto &command : post.commands)
		collectors[NamespaceOf(command)].AddCommand(*command);

	NamespaceGates gates;
	for (auto &entry : collectors) {
		const auto gate = MakeSectionLoadGate(list_name + L" " + entry.first, entry.second, has_pre.count(entry.first) != 0);
		if (gate)
			gates[entry.first] = gate;
	}

	return gates;
}

void WrapNamespaceRuns(xxmi::ScriptProgram &program, const NamespaceGates &gates, const bool one_shot)
{
	xxmi::ScriptProgram::Commands wrapped;
	size_t first = 0;

	while (first < program.commands.size()) {
		const std::wstring &ini_namespace = NamespaceOf(program.commands[first]);
		size_t end = first + 1;
		while (end < program.commands.size() && NamespaceOf(program.commands[end]) == ini_namespace)
			end++;

		const auto found = gates.find(ini_namespace);
		const std::shared_ptr<SectionLoadGate> gate = found == gates.end() ? nullptr : found->second;

		if (gate || one_shot) {
			const auto block = std::make_shared<GatedBlockCommand>(program, gate, one_shot);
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

void GatePartitionedList(const std::wstring &list_name, xxmi::ScriptProgram &pre, xxmi::ScriptProgram &post, const bool one_shot)
{
	const NamespaceGates gates = BuildNamespaceGates(list_name, pre, post);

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

void ForgetPendingConstants()
{
	pending_constants_blocks.clear();
}

void RetryPendingConstants(xxmi::d3d11::D3D11Device *device, xxmi::d3d11::D3D11Context *context)
{
	if (!pending_constants_blocks.any())
		return;

	auto &runtime = G->runtime_d3d11;

	// Persisted values loaded by deferred [Constants] blocks do not make the config dirty,
	// but a change made earlier stays pending until it is saved.
	const bool was_dirty = G->config.user_config_dirty;

	retrying_constants = true;
	xxmi::PreSkips pre_skips;
	RunCommandList(device, context, &runtime.constants_command_list, nullptr, false,
		xxmi::GraphicsEventType::Standalone, &pre_skips);
	RunCommandList(device, context, &runtime.post_constants_command_list, nullptr, true,
		xxmi::GraphicsEventType::Standalone, &pre_skips);
	retrying_constants = false;
	G->config.user_config_dirty = was_dirty;
}
