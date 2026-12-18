// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"
#include "../../../Core/Commands/IndexedParamOverride.h"
#include "../../../Core/CacheReadTypes.h"
#include "../../../Core/FilterIndexLookup.h"
#include "../../../Core/Hash.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


#pragma region SlotFilterOperation

// Release any SRV references still held by the cache when it is destroyed.
InitialTexturesSnapshot::~InitialTexturesSnapshot()
{
	Clear();
}

void InitialTexturesSnapshot::ResetMatches()
{
	if (!active)
		return;

	for (UINT slot = first_srv_slot; slot <= last_srv_slot; ++slot)
	{
		if (initial_textures[slot])
		{
			// Reset the best accepted Hamming distance for this slot.
			// 65 indicates that no matching filter has been accepted.
			hamming_distance[slot] = 65;
		}
	}
}

// Release the references acquired by the most recent snapshot and reset its state.
void InitialTexturesSnapshot::Clear()
{
	if (!active)
		return;

	// Snapshot references are confined to the recorded pixel-shader SRV range.
	for (UINT slot = first_srv_slot; slot <= last_srv_slot; ++slot)
	{
		if (initial_textures[slot])
		{
			// Release the reference acquired by PSGetShaderResources.
			initial_textures[slot]->Release();
			initial_textures[slot] = nullptr;

			// Reset the best accepted Hamming distance for this slot.
			// 65 indicates that no matching filter has been accepted.
			hamming_distance[slot] = 65;
		}
	}

	active = false;
}

// Resolve the binding metadata for the pixel shader currently bound to the context.
// Returns nullptr if the current shader or its binding metadata cannot be found.
static const ShaderBindings* ResolvePixelShaderBindings(CommandListState* state)
{
	if (!state || !state->mContext)
		return nullptr;

	ID3D11PixelShader* shader = state->mContext->mCurrentPixelShaderHandle;

	if (!shader)
		return nullptr;

	// Find the shader's registered hash.
	auto shader_it = lookup_shader_hash(shader);
	if (shader_it == G->shaders_d3d11.mShaders.end())
		return nullptr;

	// Find the resource binding metadata associated with that shader hash.
	auto bindings_it = G->shaders_d3d11.mShaderBindingsCache.find(shader_it->second);
	if (bindings_it == G->shaders_d3d11.mShaderBindingsCache.end())
	{
		assert(false);
		return nullptr;
	}

	return &bindings_it->second;
}

void InitialTexturesSnapshot::SnapshotInitialTextures(CommandListState* state)
{
	if (!state || !state->mContext || !state->mOrigContext1)
		return;

	const unsigned current_frame_number = G->timing.frame_no;
	const unsigned current_call_number = state->mContext->GetCallNumber();

	// A snapshot is taken at most once per draw.
	if (active)
	{
        // A snapshot is reusable only within the same frame AND draw.
        if (frame_number == current_frame_number && call_number == current_call_number)
			return;

		// Clear existing snapshot.
		Clear();
	}

	// Mark the snapshot as active for this draw.
	active = true;
	frame_number = current_frame_number;
	call_number = current_call_number;

	// Resolve the resource slots declared by the currently bound pixel shader.
	const ShaderBindings* bindings = ResolvePixelShaderBindings(state);

	if (!bindings || !bindings->resource_slots.count)
		return;

	const auto& range = bindings->resource_slots;

	// Remember the complete range so matching and restoration use the same slots.
	// The range may include slots that are not declared as SRVs.
	first_srv_slot = range.first;
	last_srv_slot = range.last;

	const auto& resources = bindings->resources;

	UINT slot = range.first;

	while (slot <= range.last)
	{
		// Skip slots not declared as SRVs by this shader.
		while (slot <= range.last && !(static_cast<float>(resources[slot].type) > 0.0f))
			++slot;

		if (slot > range.last)
			break;

		// Collect a contiguous run of declared SRV slots.
		// Querying contiguous runs avoids requesting undeclared slots.
		const UINT first = slot;

		while (slot <= range.last && static_cast<float>(resources[slot].type) > 0.0f)
			++slot;

		const UINT count = slot - first;

		// The snapshot is of what is really bound:
		FlushD3D11ScriptSlots(state);

		// The tracker lends its views, so each non-null one is AddRef'd here.
		// These references are retained by the cache until next SnapshotInitialTextures or Clear.
		state->mContext->mTracker.ShaderResources(Stage::PS, first, count, initial_textures.data() + first);
		add_ref_slots(initial_textures.data() + first, count);

		// Initialize the best Hamming distance for each captured, non-null initial SRV.
		// A value of 65 means no filter has matched yet.
		for (UINT i = first; i < first + count; ++i)
		{
			if (initial_textures[i])
				hamming_distance[i] = 65;
		}
	}
}

// Capture the initial pixel-shader SRV references for the current draw.
// This snapshot is shared by all TextureOverrideOperations executed during the draw.
void SnapshotInitialTexturesOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	if (!state || !state->mContext)
		return;

	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();

	snapshot.SnapshotInitialTextures(state);
}

// Configure the source and destination targets used to restore initial SRV references.
RestoreInitialTexturesOperation::RestoreInitialTexturesOperation()
{
	// The initial texture reference is the source.
	src.spec.type = ResourceCopyTargetType::SHADER_RESOURCE;
	src.spec.evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE;

	// Restore the reference to the corresponding pixel-shader SRV slot.
	dst.spec.type = ResourceCopyTargetType::SHADER_RESOURCE;
	dst.spec.evaluation_mode = ResourceCopyTargetEvaluationMode::RESOURCE;
	dst.spec.shader_type = L'p';

	// Restore references rather than copying resource contents.
	options = ResourceCopyOptions::REFERENCE;
}

// Restore all initial pixel-shader SRV references captured by the current draw.
void RestoreInitialTexturesOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	if (!state || !state->mContext)
		return;

	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();

	// Only active snapshot can be restored.
	if (!snapshot.active)
		return;

	// The snapshot must be restored using the same frame AND draw in which it was captured.
	// Clear it if that invariant has been violated.
	if (snapshot.frame_number != G->timing.frame_no || snapshot.call_number != state->mContext->GetCallNumber())
	{
		assert(false);
		snapshot.Clear();
		return;
	}

	for (UINT slot = snapshot.first_srv_slot; slot <= snapshot.last_srv_slot; ++slot)
	{
		ID3D11ShaderResourceView* initial_srv = snapshot.initial_textures[slot];

		// Ignore undeclared slots and declared slots that had no bound SRV.
		if (!initial_srv)
			continue;

		// Retrieve the resource associated with the initial SRV.
		ID3D11Resource* initial_resource = nullptr;
		initial_srv->GetResource(&initial_resource);

		if (!initial_resource)
			continue;

		// Restore this slot through the inherited resource-copy mechanism.
		dst.spec.slot = slot;

		CopyResourceToResource(state, ResourceCopyInfo(initial_resource, initial_srv));

		initial_resource->Release();
	}

	// All SRV slots were reset to initial textures, any existing matches data is now obsolete.
	snapshot.ResetMatches();
}

// Calculate the Hamming distance between a filter and each captured initial SRV whose format matches the filter.
// Returns the smallest valid distance, or 65 if no comparison succeeds.
unsigned FindBestMatchingTextureDistance(CommandListState* state, ResourceFilter* slot_filter, std::array<uint8_t, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT>& distances)
{
	// GetDhash hashes through cs-t0:
	FlushD3D11ScriptSlots(state);

	// Initialize every slot as having no valid comparison.
	// This also excludes undeclared slots and slots without initial SRVs.
	distances.fill(65);

	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();

	unsigned best_distance = 65;

	for (UINT slot = snapshot.first_srv_slot; slot <= snapshot.last_srv_slot; ++slot)
	{
		ID3D11ShaderResourceView* initial_srv = snapshot.initial_textures[slot];

		// Only slots containing an initial SRV can participate in matching.
		if (!initial_srv)
			continue;

		// If match_format is provided, skip slot on format mismatch.
		if ((DXGI_FORMAT)slot_filter->match_format != DXGI_FORMAT_UNKNOWN)
		{
			// Only compare textures with the same SRV format as the filter.
			D3D11_SHADER_RESOURCE_VIEW_DESC srv_desc = {};
			initial_srv->GetDesc(&srv_desc);

			if (srv_desc.Format != (DXGI_FORMAT)slot_filter->match_format)
				continue;
		}

		// Retrieve the initial resource so its dHash can be calculated.
		ID3D11Resource* initial_resource = nullptr;
		initial_srv->GetResource(&initial_resource);

		if (!initial_resource)
			continue;

		uint64_t initial_dhash = 0;

		// Calculate the initial texture's dHash and compare it with the filter's precomputed match_dhash.
		const bool has_dhash = GetDhash(state->mContext, initial_resource, G->resources.dhash_mip_size, G->resources.dhash_allow_rehash, initial_dhash, initial_srv);

		initial_resource->Release();

		// A failed dHash calculation makes this slot ineligible for matching.
		if (!has_dhash)
			continue;

		// Store this filter's distance for the slot.
		const unsigned distance = xxmi::core::HammingDistance(slot_filter->match_dhash, initial_dhash);

		// Keep track of the smallest valid distance across all eligible slots.
		distances[slot] = static_cast<uint8_t>(distance);

		if (distance < best_distance)
			best_distance = distance;
	}

	return best_distance;
}

// Replace the initial SRVs whose distance equals the best distance found for the current filter,
// provided that distance improves on the best distance previously accepted for each individual slot.
void SlotFilterOperation::ReplaceBestMatchingTextures(
	CommandListState* state, const ResourceCopyInfo& source_info, const std::array<uint8_t, SLOT_COUNT>& distances, unsigned best_distance
)
{
	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();

	for (UINT slot = snapshot.first_srv_slot; slot <= snapshot.last_srv_slot; ++slot)
	{
		// Only slots with a captured initial SRV are eligible for replacement.
		if (!snapshot.initial_textures[slot])
			continue;

		const uint8_t distance = distances[slot];

		// Replace only slots tied at this filter's global best distance.
		// Also require the distance to be the same or improve on the best match already accepted for this slot during the current draw.
		if (distance != best_distance || distance > snapshot.hamming_distance[slot])
			continue;

		// Configure the inherited destination to target this pixel-shader slot.
		dst.spec.slot = slot;

		// Use the base resource-copy operation to create and bind the compatible SRV reference in the destination slot.
		CopyResourceToResource(state, source_info);

		// Record the improved match so a less accurate filter cannot replace it later in the same draw.
		snapshot.hamming_distance[slot] = distance;
	}
}

// Find the best matching initial texture slots for this filter and replace every slot tied at the best distance when the match is within the confidence threshold and improves on that slot's previously accepted match.
void SlotFilterOperation::OverrideMatchingTextures(CommandListState* state)
{
	if (!state || !state->mContext || !dst.slot_filter)
		return;

	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();

	unsigned current_call_number = state->mContext->GetCallNumber();

	// All matching operations must use the snapshot captured for the current draw.
	if (!snapshot.active || snapshot.frame_number != G->timing.frame_no || snapshot.call_number != current_call_number)
	{
		// Try to capture a snapshot automatically.
		snapshot.SnapshotInitialTextures(state);

		if (!snapshot.active || snapshot.frame_number != G->timing.frame_no || snapshot.call_number != current_call_number)
		{
			assert(false);
			return;
		}
	}

	ResourceFilter* slot_filter = dst.GetSlotFilter();

	// Convert confidence into the maximum acceptable Hamming distance.
	// For example, 0.75 confidence permits a distance of 16.
	// The comparison below is inclusive: a distance equal to this limit is accepted.
	const unsigned max_distance = static_cast<unsigned>((1.0f - slot_filter->match_confidence) * 64.0f);

	std::array<uint8_t, SLOT_COUNT> distances;

	// Pass 1: calculate the filter's distance against every eligible initial SRV in the shared snapshot and identify the global best distance.
	const unsigned best_distance = FindBestMatchingTextureDistance(state, slot_filter, distances);

	// Reject the filter if no valid match was found within the threshold.
	if (best_distance > max_distance)
		return;

	ResourceCopyInfo source_info;

	// Resolve the replacement resource and view using the inherited source target.
	source_info.resource = src.GetResource(state, &source_info, &dst);

	if (!source_info.resource && src.spec.type != ResourceCopyTargetType::EMPTY)
	{
		if (source_info.view)
			source_info.view->Release();
		return;
	}

	// Pass 2: replace all slots tied at the filter's global best distance. A slot is updated only when this filter improves on the best distance already accepted for that slot during the current draw.
	ReplaceBestMatchingTextures(state, source_info, distances, best_distance);

	// Release the temporary references returned while resolving the source.
	if (source_info.view)
		source_info.view->Release();

	if (source_info.resource)
		source_info.resource->Release();
}

void SlotFilterOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	OverrideMatchingTextures(state);
}

#pragma endregion SlotFilterOperation


#pragma region LayoutElementOperation

void LayoutElementOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	override.match.semantic_index = (UINT)dst.member_args[1].GetValue(state);

	if (state->input_layout_overrides.empty())
		state->input_layout_overrides.reserve(16);

	state->input_layout_overrides.push_back(&override);

	const auto& added = state->input_layout_overrides.back();
}

#pragma endregion LayoutElementOperation
