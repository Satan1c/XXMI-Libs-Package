#pragma once

#include "Graphics/DirectX11/Commands/CommandList.h"
#include <initializer_list>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "Core/Runtime/ScriptRuntime.h"
#include <atomic>
#include <memory>
#include <string>

// A file-backed custom resource a program can reach,
// and the destinations of the reference copies that read it.
struct SectionResource {
	CustomResource *resource;
	std::vector<ResourceCopyTarget*> destinations;

	// The bind and misc flags ResourceCopyTarget::GetResource would add on a first use through each destination.
	// Without a state a destination that only the state can answer (this) adds none.
	void UnionFlags(CommandListState *state, D3D11_BIND_FLAG *bind_flags, D3D11_RESOURCE_MISC_FLAG *misc_flags) const;
};

// The file-backed custom resources a program can reach, through every nested list and branch.
class SectionResourceCollector {
public:
	void AddProgram(xxmi::ScriptProgram &program);
	void AddCommand(xxmi::ScriptCommand &command);

	std::vector<SectionResource> Take();

private:
	std::unordered_set<xxmi::ScriptProgram*> visited;
	std::unordered_map<CustomResource*, size_t> indices;
	std::vector<SectionResource> resources;

	SectionResource &Entry(CustomResource *resource);
	void AddTarget(ResourceCopyTarget &target, ResourceCopyTarget *flags_from = nullptr);
	void AddTargets(std::initializer_list<ResourceCopyTarget*> targets);
	void AddCopy(ResourceCopyTarget &src, ResourceCopyTarget &dst, bool src_takes_dst_flags);
	void AddBranch(const std::shared_ptr<xxmi::ScriptProgram> &branch);
	void AddNestedPrograms(xxmi::ScriptCommand &command);
};

struct ID3D11Device;

// With async_resource_load a file-backed custom resource reads as null until its read is applied.
// A gated section's command list therefore does not run until every file-backed custom resource it can reach has finished loading
// (applied or failed),
// so one-shot logic never captures a resource that is still empty.
// The draw or dispatch the section hangs off is never held back,
// and nothing here waits.

// Bumped whenever any custom resource is reset, which invalidates every gate's ready state.
void BumpLoadGateGeneration();

// The device the gates start and finish file reads on; set by every command list run.
void SetLoadGateDevice(ID3D11Device *device);

class SectionLoadGate : public xxmi::PairedLoadGate {
public:
	SectionLoadGate(std::wstring name, std::vector<SectionResource> resources, bool has_pre);

protected:
	bool IsReady(xxmi::ExecutionContext &context) override;

private:
	std::wstring name;
	std::vector<SectionResource> resources;
	std::atomic<bool> logged{false};
	std::atomic<unsigned> ready_generation{0};

	bool Ready(CommandListState *state);
	size_t AdvanceLoads(CommandListState *state);
	void LogHold(size_t pending);
};

// Null when the collector found nothing to wait for.
std::shared_ptr<SectionLoadGate> MakeSectionLoadGate(const std::wstring &name, SectionResourceCollector &collector, bool has_pre);

// Attaches a gate to every section that can reach a file-backed custom resource.
// Call once after the command lists are parsed, linked and optimised.
void BuildSectionLoadGates();

namespace xxmi::d3d11 {
class D3D11Device;
class D3D11Context;
}

// Remembers which ini file each top-level command of a global list (Present, Constants, ...) came from,
// so BuildPartitionedListGates can gate each ini file's part of the merged list on its own.
// Construct before parsing a line, call Record() after it was parsed.
class CommandNamespaceRecorder {
public:
	CommandNamespaceRecorder(const wchar_t *list_id, xxmi::ScriptProgram *pre, xxmi::ScriptProgram *post);
	void Record(const std::wstring &ini_namespace);

private:
	xxmi::ScriptProgram *pre;
	xxmi::ScriptProgram *post;
	size_t pre_count = 0;
	size_t post_count = 0;
	bool active;
};

// Gates each ini file's part of the global lists, then forgets which file each command came from.
void BuildPartitionedListGates();

// Called when [Constants] is cleared: the blocks that were held back are destroyed with it.
void ForgetPendingConstants();

// [Constants] runs once, so a part of it that was held back must be retried until it has run.
void RetryPendingConstants(xxmi::d3d11::D3D11Device *device, xxmi::d3d11::D3D11Context *context);
