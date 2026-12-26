#pragma once

#include "Graphics/DirectX11/Commands/CommandListInternal.h"

// The cs-t, cs-u and cs-cb slots that the command lists of a custom shader replace, kept to be put back afterwards.
// They are saved at the first write to them, so a custom shader that writes none pays only for the check.
//
// Reads the real slots without a flush:
// nothing is pending when a custom shader starts, and a bind its lists leave pending is for a slot saved before it.
class SavedComputeSlots {
public:
	// Receives the writes made through the state while it lives; a nested custom shader takes over until it ends.
	explicit SavedComputeSlots(CommandListState *state);
	~SavedComputeSlots();
	SavedComputeSlots(const SavedComputeSlots&) = delete;
	SavedComputeSlots& operator=(const SavedComputeSlots&) = delete;

	// Called before a write to a compute shader slot; a slot that is already saved keeps its first value.
	void Save(ResourceCopyTargetType type, unsigned first, unsigned count);

	// After the outputs were restored: a view of a resource that is still bound as one would come out unbound.
	void Restore();

private:
	CommandListState *state;
	D3D11StateTracker &tracker;
	SavedComputeSlots *outer;

	// Not zeroed: an entry is valid only while its slot is marked, or below num_uavs.
	uint64_t srv_marks[xxmi::d3d11::kSrvSlots / 64] = {};
	uint64_t cb_marks = 0;
	unsigned num_uavs = 0;
	ID3D11ShaderResourceView *srvs[xxmi::d3d11::kSrvSlots];
	ID3D11UnorderedAccessView *uavs[xxmi::d3d11::kUavSlots];
	ID3D11Buffer *cbs[xxmi::d3d11::kCbSlots];
	UINT cb_offsets[xxmi::d3d11::kCbSlots];
	UINT cb_sizes[xxmi::d3d11::kCbSlots];

	void SaveShaderResources(unsigned first, unsigned count);
	void SaveUnorderedAccessViews();
	void SaveConstantBuffers(unsigned first, unsigned count);
};
