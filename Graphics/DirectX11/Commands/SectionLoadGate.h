#pragma once

#include "SectionResourceCollector.h"
#include "../../../Core/Runtime/LoadGate.h"

#include <memory>
#include <string>
#include <vector>

struct ID3D11Device;

// With async_resource_load a file-backed custom resource reads as null until its read is applied.
// A gated section's command list therefore does not run until every file-backed
// custom resource it can reach has finished loading (applied or failed),
// so one-shot logic never captures a resource that is still empty.
// The draw or dispatch the section hangs off is never held back, and nothing here waits.

// Bumped whenever any custom resource is reset, which invalidates every gate's ready state.
void BumpLoadGateGeneration();

// The device the gates start and finish file reads on; set by every command list run.
void SetLoadGateDevice(ID3D11Device *device);

class SectionLoadGate : public xxmi::LoadGate {
public:
	SectionLoadGate(std::wstring name, std::vector<SectionResource> resources, bool has_pre);

	bool Allows(xxmi::ExecutionContext &context, bool post) override;

private:
	std::wstring name;
	std::vector<SectionResource> resources;
	bool has_pre;
	bool logged = false;
	unsigned ready_generation = 0;

	// Kept here for a run that belongs to no draw:
	std::vector<const void*> undrawn_pre_skips;

	bool Ready();
	size_t AdvanceLoads();
	void LogHold(size_t pending);

	std::vector<const void*> &PreSkips(xxmi::ExecutionContext &context);
	void NotePreSkipped(xxmi::ExecutionContext &context, bool skipped);
	bool TakePreSkipped(xxmi::ExecutionContext &context);
};

// Null when the collector found nothing to wait for.
std::shared_ptr<SectionLoadGate> MakeSectionLoadGate(const std::wstring &name, SectionResourceCollector &collector, bool has_pre);
