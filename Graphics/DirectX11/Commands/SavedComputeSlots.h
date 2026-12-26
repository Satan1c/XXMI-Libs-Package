#pragma once

#include "Graphics/DirectX11/Commands/CommandListInternal.h"

// The cs-t, cs-u and cs-cb slots that the command lists of a custom shader replace, kept to be put back afterwards.
// They are saved at the first write to them, so a custom shader that writes none pays only for the check.
//
// D3D11 also empties a t or u slot when its resource is bound as an output.
// If the lists can write a compute slot, all of those are therefore saved before the first output bind.
//
// Reads the real slots without a flush:
// nothing is pending when a custom shader starts, and a bind its lists leave pending is for a slot saved before it.
class SavedComputeSlots {
public:
	// Receives the writes made through the state while it lives.
	// A nested custom shader takes over until it ends, and passes them on to the ones around it.
	SavedComputeSlots(CommandListState *state, bool writes_compute_slots);
	~SavedComputeSlots();
	SavedComputeSlots(const SavedComputeSlots&) = delete;
	SavedComputeSlots& operator=(const SavedComputeSlots&) = delete;

	// Called before a write to a compute shader slot; a slot that is already saved keeps its first value.
	void Save(ResourceCopyTargetType type, unsigned first, unsigned count);
	// Called before a bind to a slot of a graphics output.
	void SaveBeforeOutputBind(ResourceCopyTargetType type);

	// After the outputs were restored: a view of a resource that is still bound as one would come out unbound.
	void Restore();

private:
	CommandListState *state;
	D3D11StateTracker &tracker;
	SavedComputeSlots *outer;
	bool writes_compute_slots;
	bool stream_output_bound = false;

	// Not zeroed: an entry is valid only while its slot is marked, or below num_uavs.
	uint64_t srv_marks[xxmi::d3d11::kSrvSlots / 64] = {};
	uint64_t cb_marks = 0;
	unsigned num_uavs = 0;
	ID3D11ShaderResourceView *srvs[xxmi::d3d11::kSrvSlots];
	ID3D11UnorderedAccessView *uavs[xxmi::d3d11::kUavSlots];
	ID3D11Buffer *cbs[xxmi::d3d11::kCbSlots];
	UINT cb_offsets[xxmi::d3d11::kCbSlots];
	UINT cb_sizes[xxmi::d3d11::kCbSlots];

	void SaveSlots(ResourceCopyTargetType type, unsigned first, unsigned count);
	void SaveAllViews();
	void SaveShaderResources(unsigned first, unsigned count);
	void SaveUnorderedAccessViews();
	void SaveConstantBuffers(unsigned first, unsigned count);

	bool HoldsViewOf(const ID3D11Resource *resource) const;
	void UnbindStreamOutputsOfSavedViews();
};

// Settles CustomShader::writes_compute_slots. Call once the command lists are parsed, linked and optimised.
void find_compute_slot_writers();
