// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/SavedComputeSlots.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Core/BoundSlots.h"
#include "Core/Commands/ScriptCommands.h"
#include <algorithm>

using xxmi::d3d11::kCbSlots;
using xxmi::d3d11::kSoSlots;
using xxmi::d3d11::kSrvSlots;
using xxmi::d3d11::kUavSlots;

static constexpr wchar_t COMPUTE_STAGE = L'c';

template <typename T>
static void release_run(T *const *array, const unsigned first, const unsigned count)
{
	for (unsigned i = first; i < first + count; i++) {
		if (array[i])
			array[i]->Release();
	}
}

// From the constants of 16 bytes that D3D11 reports to the bytes that set_constant_buffer_windows() takes.
static void window_to_bytes(ID3D11Buffer *buffer, UINT *offset, UINT *size)
{
	ResourceCopyInfo info(buffer, nullptr);
	info.offset = *offset * 16;
	info.size = *size * 16;

	const xxmi::ConstantBufferWindow window = constant_buffer_window(info);
	*offset = window.offset;
	*size = window.size;
}

SavedComputeSlots::SavedComputeSlots(CommandListState *state, const bool writes_compute_slots) :
	state(state),
	tracker(state->mContext->mTracker),
	outer(state->saved_compute_slots),
	writes_compute_slots(writes_compute_slots)
{
	state->saved_compute_slots = this;
}

SavedComputeSlots::~SavedComputeSlots()
{
	state->saved_compute_slots = outer;

	release_run(uavs, 0, num_uavs);
	xxmi::ForEachMarkedRun(srv_marks, kSrvSlots, [&](const unsigned first, const unsigned count) { release_run(srvs, first, count); });
	xxmi::ForEachMarkedRun(&cb_marks, kCbSlots, [&](const unsigned first, const unsigned count) { release_run(cbs, first, count); });
}

void SavedComputeSlots::Save(const ResourceCopyTargetType type, const unsigned first, const unsigned count)
{
	SaveSlots(type, first, count);

	// An outer custom shader may have to save all views while this one runs,
	// and must not take what this one bound for what was there before:
	for (SavedComputeSlots *saved = outer; saved; saved = saved->outer) {
		if (saved->writes_compute_slots)
			saved->SaveSlots(type, first, count);
	}
}

void SavedComputeSlots::SaveBeforeOutputBind(const ResourceCopyTargetType type)
{
	for (SavedComputeSlots *saved = this; saved; saved = saved->outer) {
		if (type == ResourceCopyTargetType::STREAM_OUTPUT)
			saved->stream_output_bound = true;

		if (saved->writes_compute_slots)
			saved->SaveAllViews();
	}
}

void SavedComputeSlots::SaveSlots(const ResourceCopyTargetType type, const unsigned first, const unsigned count)
{
	switch (type) {
	case ResourceCopyTargetType::SHADER_RESOURCE:
		SaveShaderResources(first, count);
		break;
	case ResourceCopyTargetType::CONSTANT_BUFFER:
		SaveConstantBuffers(first, count);
		break;
	case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
		// D3D11 unbinds the resource of a new UAV from every other slot that holds it,
		// so any t or u slot may need its old view back:
		SaveAllViews();
		break;
	default:
		break;
	}
}

void SavedComputeSlots::SaveAllViews()
{
	SaveShaderResources(0, kSrvSlots);
	SaveUnorderedAccessViews();
}

void SavedComputeSlots::SaveShaderResources(const unsigned first, const unsigned count)
{
	// D3D11 drops a bind past the last slot, so there is nothing to keep for it:
	if (!xxmi::RangeFits(first, count, kSrvSlots))
		return;

	xxmi::MarkNewSlots(srv_marks, first, count, [&](const unsigned run, const unsigned run_count) {
		GetShaderResourcesBatch(tracker, COMPUTE_STAGE, run, run_count, &srvs[run]);
	});
}

void SavedComputeSlots::SaveUnorderedAccessViews()
{
	if (num_uavs)
		return;

	num_uavs = tracker.UavCap();
	GetUnorderedAccessViewsBatch(tracker, COMPUTE_STAGE, 0, num_uavs, uavs);
}

void SavedComputeSlots::SaveConstantBuffers(const unsigned first, const unsigned count)
{
	// As for shader resources:
	if (!xxmi::RangeFits(first, count, kCbSlots))
		return;

	xxmi::MarkNewSlots(&cb_marks, first, count, [&](const unsigned run, const unsigned run_count) {
		GetConstantBuffersBatch(tracker, COMPUTE_STAGE, run, run_count, &cbs[run], &cb_offsets[run], &cb_sizes[run]);

		for (unsigned slot = run; slot < run + run_count; slot++)
			window_to_bytes(cbs[slot], &cb_offsets[slot], &cb_sizes[slot]);
	});
}

bool SavedComputeSlots::HoldsViewOf(const ID3D11Resource *resource) const
{
	const auto is_view_of_resource = [resource](ID3D11View *view) { return view && ViewMatchesResource(view, resource); };

	bool found = std::any_of(uavs, uavs + num_uavs, is_view_of_resource);
	xxmi::ForEachMarkedRun(srv_marks, kSrvSlots, [&](const unsigned first, const unsigned count) {
		found = found || std::any_of(&srvs[first], &srvs[first] + count, is_view_of_resource);
	});

	return found;
}

// Stream output targets stay bound after a custom shader, and D3D11 refuses a view of a buffer that is bound as one.
// Such a target is never the game's: while it was bound, there was no view of its buffer to save.
void SavedComputeSlots::UnbindStreamOutputsOfSavedViews()
{
	ID3D11Buffer *targets[kSoSlots];
	tracker.StreamOutputTargets(kSoSlots, targets);

	bool unbinds = false;
	for (ID3D11Buffer *&target : targets) {
		if (target && HoldsViewOf(target)) {
			target = nullptr;
			unbinds = true;
		}
	}

	if (!unbinds)
		return;

	// The other targets go on after what was last written to them:
	UINT offsets[kSoSlots];
	std::fill_n(offsets, kSoSlots, static_cast<UINT>(-1));

	tracker.Context()->SOSetTargets(kSoSlots, targets, offsets);
	tracker.RecordStreamOutputTargets(kSoSlots, targets);
}

void SavedComputeSlots::Restore()
{
	if (stream_output_bound)
		UnbindStreamOutputsOfSavedViews();

	if (num_uavs) {
		UINT counters[kUavSlots];
		std::fill_n(counters, num_uavs, xxmi::UAV_COUNT_KEEP);
		SetUnorderedAccessViewsBatch(tracker, COMPUTE_STAGE, 0, num_uavs, uavs, counters);
	}

	xxmi::ForEachMarkedRun(srv_marks, kSrvSlots, [&](const unsigned first, const unsigned count) {
		SetShaderResourcesBatch(tracker, COMPUTE_STAGE, first, count, &srvs[first]);
	});

	xxmi::ForEachMarkedRun(&cb_marks, kCbSlots, [&](const unsigned first, const unsigned count) {
		set_constant_buffer_windows(tracker, COMPUTE_STAGE, first, count, &cbs[first], &cb_offsets[first], &cb_sizes[first]);
	});
}

static bool may_be_compute_slot(const ResourceCopyTarget &dst)
{
	// "this" is the slot that a texture override matched, known only when it runs:
	return dst.spec.shader_type == COMPUTE_STAGE || dst.spec.type == ResourceCopyTargetType::THIS_RESOURCE;
}

// A nested custom shader does not count: it puts back the slots it writes.
static bool may_write_compute_slot(xxmi::ScriptCommand &command)
{
	// The lists it runs depend on what it finds bound:
	if (dynamic_cast<CheckTextureOverrideCommand*>(&command))
		return true;

	if (const auto *copy = dynamic_cast<ResourceCopyOperation*>(&command))
		return may_be_compute_slot(copy->dst);

	if (const auto *copy = dynamic_cast<SlotRangeCopyOperation*>(&command))
		return may_be_compute_slot(copy->dst);

	return false;
}

void find_compute_slot_writers()
{
	for (auto &entry : customShaders) {
		CustomShader &shader = entry.second;
		shader.writes_compute_slots = xxmi::CanRunCommand({&shader.command_list, &shader.post_command_list}, may_write_compute_slot);
	}
}
