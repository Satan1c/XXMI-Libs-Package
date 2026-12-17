#include "SectionLoadGate.h"

#include "CommandList.h"
#include "../D3D11ScriptBackend.h"
#include "../globals.h"

#include <algorithm>
#include <atomic>

// Starts at 1 so that a gate's ready_generation of 0 means "not ready".
static std::atomic<unsigned> load_gate_generation{1};
static ID3D11Device *load_gate_device = nullptr;

void BumpLoadGateGeneration()
{
	load_gate_generation++;
}

void SetLoadGateDevice(ID3D11Device *device)
{
	load_gate_device = device;
}

SectionLoadGate::SectionLoadGate(std::wstring name, std::vector<SectionResource> resources, bool has_pre) :
	name(std::move(name)),
	resources(std::move(resources)),
	has_pre(has_pre)
{}

bool SectionLoadGate::Allows(xxmi::ExecutionContext &context, bool post)
{
	// The post list follows its pre list, so that both are skipped for the same draw:
	if (post && has_pre)
		return !TakePreSkipped(context);

	const bool ready = Ready();
	if (!post)
		NotePreSkipped(context, !ready);
	return ready;
}

bool SectionLoadGate::Ready()
{
	if (ready_generation == load_gate_generation)
		return true;

	const size_t pending = AdvanceLoads();
	if (pending) {
		LogHold(pending);
		return false;
	}

	ready_generation = load_gate_generation;
	return true;
}

size_t SectionLoadGate::AdvanceLoads()
{
	size_t pending = 0;

	// Every resource is advanced, not just the first pending one, so that all the reads start together:
	for (const SectionResource &entry : resources) {
		D3D11_BIND_FLAG bind_flags = (D3D11_BIND_FLAG)0;
		D3D11_RESOURCE_MISC_FLAG misc_flags = (D3D11_RESOURCE_MISC_FLAG)0;

		// The gate creates the resource, so it needs the flags a first use would have given it:
		entry.UnionFlags(&bind_flags, &misc_flags);

		if (!entry.resource->AdvanceFileLoad(load_gate_device, bind_flags, misc_flags))
			pending++;
	}

	return pending;
}

void SectionLoadGate::LogHold(size_t pending)
{
	if (logged)
		return;
	logged = true;

	LogInfoW(L"Holding [%s] until %zu custom resource file(s) finish loading\n", name.c_str(), pending);
}

// A nested draw can run this gate again between a draw's pre and post lists,
// so the decision rides on the draw it was made for.
std::vector<const void*> &SectionLoadGate::PreSkips(xxmi::ExecutionContext &context)
{
	auto *state = dynamic_cast<CommandListState*>(&context);

	return state && state->call_info ? state->call_info->skipped_pre_gates : undrawn_pre_skips;
}

void SectionLoadGate::NotePreSkipped(xxmi::ExecutionContext &context, bool skipped)
{
	std::vector<const void*> &skips = PreSkips(context);

	std::erase(skips, static_cast<const void*>(this));
	if (skipped)
		skips.push_back(this);
}

bool SectionLoadGate::TakePreSkipped(xxmi::ExecutionContext &context)
{
	std::vector<const void*> &skips = PreSkips(context);
	auto found = std::find(skips.begin(), skips.end(), static_cast<const void*>(this));

	if (found == skips.end())
		return false;

	skips.erase(found);
	return true;
}

std::shared_ptr<SectionLoadGate> MakeSectionLoadGate(const std::wstring &name, SectionResourceCollector &collector, bool has_pre)
{
	std::vector<SectionResource> resources = collector.Take();

	if (resources.empty())
		return nullptr;

	return std::make_shared<SectionLoadGate>(name, std::move(resources), has_pre);
}
