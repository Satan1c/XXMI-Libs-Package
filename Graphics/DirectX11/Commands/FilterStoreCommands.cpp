// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Core/Expressions/Expressions.h"
#include "Core/ResourceRegions.h"
#include "Core/Hash.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"
#include "Core/Values.h"
#include <array>

// Atomic: a filter can be reassigned from a command list while another thread matches a pool.
static std::atomic<uint64_t> filter_rules_revision = 0;

uint64_t FilterRulesRevision()
{
	return filter_rules_revision.load();
}

void BumpFilterRulesRevision()
{
	filter_rules_revision.fetch_add(1);
}

ResourceFilter* ResourceFilter::ResolveFilter()
{
	return source_filter ? source_filter->ResolveFilter() : this;
}

bool ResourceFilter::SetSource(ResourceFilter* src)
{
	if (src == source_filter)
		return true;

	if (!src)
	{
		source_filter = nullptr;
		BumpFilterRulesRevision();
		return true;
	}

	ResourceFilter* root = src->ResolveFilter();

	// Prevent self-reference.
	if (root == this) {
		LogOverlayW(LOG_NOTICE, L"Ignoring cyclic filter reference `%ls` <=> `%ls`\n",
			name.c_str(), src->name.c_str());
		return false;
	}

	source_filter = root;
	BumpFilterRulesRevision();
	return true;
}

void ResourceFilter::CopyMetadataFrom(const ResourceFilter& src)
{
	is_empty = src.is_empty;

	match_dhash = src.match_dhash;
	match_format = src.match_format;
	match_confidence = src.match_confidence;
	published_rules.Publish(src.RulesSnapshot());
	BumpFilterRulesRevision();
}

float ResourceFilterTarget::GetFilterId(CommandListState* state)
{
	const ResourceFilter* resource_filter = GetFilter();

	if (!resource_filter || resource_filter->is_empty)
		return 0.0f;

	// Hash 64-bit pointer to mix bits
	const uint64_t hash = xxmi::core::HashPointer(resource_filter);

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30(static_cast<uint32_t>(hash));
}

// A Core command has no keeps_binds:
// a copy that must not run over pending binds flushes them through this action.
void flush_pending_binds_action(xxmi::ExecutionContext &context)
{
	EnterD3D11Command(context, false);
}

// What the portable filter copy acts on, shared by the actions injected into it:
struct FilterCopyTargets {
	ResourceFilterTarget src;
	ResourceFilterTarget dst;
	ResourceCopyOptions options;
	ResourceFilter* failed_root = nullptr;
};

static void copy_filter_fields(FilterCopyTargets& targets, const CommandListState* state)
{
	// Operation enters "failed" state when recursively resolved SRC root is DST.
	// It allows to bail on cyclic reference to avoid runtime overhead from warnings spam.
	if (targets.failed_root) {
		if (targets.src.filter && targets.failed_root != targets.src.filter->ResolveFilter())
			targets.failed_root = nullptr;  // Recover from "failed" state if SRC root changed.
		else
			return;
	}

	if (targets.options & ResourceCopyOptions::COPY_MASK)
	{
		if (targets.options & ResourceCopyOptions::COPY) {
			COMMAND_LIST_LOG(state, "  copying filter fields\n");
			targets.dst.filter->CopyMetadataFrom(*targets.src.filter);
		}
	}
	else {
		COMMAND_LIST_LOG(state, "  copying filter by reference\n");
		if (!targets.dst.filter->SetSource(targets.src.filter)) {
			// Cyclic reference encountered. Enter "failed" state.
			targets.failed_root = targets.src.filter->ResolveFilter();
		}
	}
}

// The dispatch shape is portable (Core ResourceCommands.h).
// The filter actions keep their original bodies,
// and the failed_root cycle logic stays here because it compares ResourceFilter* roots:
static void wire_filter_copy_operation(xxmi::ResourceFilterCopyOperation& portable, const std::shared_ptr<FilterCopyTargets>& targets)
{
	portable.src_kind = (targets->src.type == ResourceFilterTargetType::FILTER)
		? xxmi::ResourceFilterCopyOperation::SourceKind::FILTER
		: xxmi::ResourceFilterCopyOperation::SourceKind::EMPTY;

	portable.enter_command = flush_pending_binds_action;
	portable.copy_filter_fields = [targets](xxmi::ExecutionContext &context) {
		copy_filter_fields(*targets, &as_d3d11_state(context));
	};
	portable.reset_filter = [targets]() {
		// Reset filter proxy state.
		targets->dst.filter->SetSource(nullptr);
	};
}

// Defined here, next to the actions it wires, which are local to this file.
std::unique_ptr<xxmi::ScriptCommand> xxmi::d3d11::D3D11CommandFactory::CreateFilterCopy(xxmi::FilterCopySpec &&spec)
{
	const auto targets = std::make_shared<FilterCopyTargets>();
	targets->src.Adopt(std::move(spec.src));
	targets->dst.Adopt(std::move(spec.dst));
	targets->options = spec.options;

	auto operation = std::make_unique<xxmi::ResourceFilterCopyOperation>();
	wire_filter_copy_operation(*operation, targets);

	return operation;
}

float MemberArg::GetValue(CommandListState* state) const
{
	if (expression)
		return expression->evaluate(state);

	return 0.0f;
}

const std::wstring& MemberArg::GetString() const
{
	return constant_string;
}

bool contains_whitespace(const wchar_t* str, size_t len)
{
	while (len--)
		if (iswspace(*str++))
			return true;
	return false;
}

bool ResourceCopyTarget::IsRange() const
{
	return spec.IsRange();
}

static xxmi::CacheReadTypes cache_read_types;

void ClearRegionHashTypes()
{
	cache_read_types.Clear();
}

DataCacheBindFlags RegionHashTypes()
{
	return cache_read_types.Types();
}

static DataCacheBindFlags cache_read_target_types(const ResourceCopyTargetType type)
{
	switch (type) {
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return DataCacheBindFlags::VERTEX_BUFFER;
		case ResourceCopyTargetType::INDEX_BUFFER:
			return DataCacheBindFlags::INDEX_BUFFER;
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return DataCacheBindFlags::CONSTANT_BUFFER;
		case ResourceCopyTargetType::SHADER_RESOURCE:
			return DataCacheBindFlags::SHADER_RESOURCE;
		case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
			return DataCacheBindFlags::UNORDERED_ACCESS;
		default:
			break;
	}

	// A custom resource, pool, `this` or a view can hold a buffer of any type:
	return DataCacheBindFlags::ALL_MASK;
}

void NoteCacheReadTarget(const xxmi::ResourceTargetSpec &spec)
{
	cache_read_types.Note(cache_read_target_types(spec.type));
}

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
static const ShaderBindings* ResolvePixelShaderBindings(const CommandListState* state)
{
	if (!state || !state->mContext)
		return nullptr;

	ID3D11PixelShader* shader = state->mContext->mCurrentPixelShaderHandle;

	if (!shader)
		return nullptr;

	// Find the shader's registered hash.
	const std::optional<UINT64> shader_hash = find_shader_hash(shader);
	if (!shader_hash)
		return nullptr;

	// Find the resource binding metadata associated with that shader hash.
	const ShaderBindings *bindings = find_shader_bindings(*shader_hash);
	assert(bindings);

	return bindings;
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

		// The snapshot is of what is bound:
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

// The filter decides on every match_ option; a failed dHash calculation makes the resource ineligible.
unsigned matched_filter_distance(const CommandListState *state, const xxmi::core::FilterRules &rules, ID3D11Resource *resource,
		ID3D11ShaderResourceView *view)
{
	xxmi::core::FilterResult result;
	const bool evaluated = EvaluateResourceFilter(state->mContext, rules, resource, view, state->call_info, result);

	return evaluated && result.matched ? result.dhash_distance : NO_FILTER_MATCH;
}

// Calculate the Hamming distance between a filter and each captured initial SRV whose format matches the filter.
// Returns the smallest valid distance, or 65 if no comparison succeeds.
unsigned FindBestMatchingTextureDistance(CommandListState* state, const ResourceFilter* slot_filter, std::array<uint8_t, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT>& distances)
{
	// GetDhash hashes through cs-t0:
	FlushD3D11ScriptSlots(state);

	// Initialize every slot as having no valid comparison.
	// This also excludes undeclared slots and slots without initial SRVs.
	distances.fill(65);

	InitialTexturesSnapshot& snapshot = state->mContext->GetInitialTexturesSnapshot();
	const std::shared_ptr<const xxmi::core::FilterRules> rules = slot_filter->RulesSnapshot();

	unsigned best_distance = 65;

	for (UINT slot = snapshot.first_srv_slot; slot <= snapshot.last_srv_slot; ++slot)
	{
		ID3D11ShaderResourceView* initial_srv = snapshot.initial_textures[slot];

		// Only slots containing an initial SRV can participate in matching.
		if (!initial_srv)
			continue;

		ID3D11Resource* initial_resource = nullptr;
		initial_srv->GetResource(&initial_resource);

		if (!initial_resource)
			continue;

		const unsigned distance = matched_filter_distance(state, *rules, initial_resource, initial_srv);

		initial_resource->Release();

		if (distance == NO_FILTER_MATCH)
			continue;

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

	const unsigned current_call_number = state->mContext->GetCallNumber();

	// All matching operations must use the snapshot captured for the current draw.
	if (!snapshot.active || snapshot.frame_number != G->timing.frame_no || snapshot.call_number != current_call_number)
	{
		// Try to capture a snapshot automatically.
		snapshot.SnapshotInitialTextures(state);

		if (!snapshot.active || snapshot.frame_number != G->timing.frame_no || snapshot.call_number != current_call_number)
			return;
	}

	ResourceFilter* slot_filter = dst.GetSlotFilter();

	// Convert confidence into the maximum acceptable Hamming distance.
	// For example, 0.75 confidence permits a distance of 16.
	// The comparison below is inclusive: a distance equal to this limit is accepted.
	const unsigned max_distance = xxmi::core::MaxDhashDistance(slot_filter->match_confidence);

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

	// Pass 2: replace all slots tied at the filter's global best distance.
	// A slot is updated only when this filter improves on the best distance already accepted for that slot during the current draw.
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

void LayoutElementOperation::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	override.match.semantic_index = xxmi::uint_from_float(dst.member_args[1].GetValue(state));

	if (state->input_layout_overrides.empty())
		state->input_layout_overrides.reserve(16);

	state->input_layout_overrides.push_back(&override);

	const auto& added = state->input_layout_overrides.back();
}

void StoreCommand::run(xxmi::ExecutionContext &execution_context)
{
	CommandListState *state = EnterD3D11Command(execution_context, keeps_binds);

	xxmi::d3d11::D3D11Context* context = state->mContext;
	ID3D11DeviceContext* orig_context = state->mOrigContext1;

	ResourceCopyInfo src_info;
	ID3D11Resource* src_resource = src.GetResource(state, &src_info);
	if (src_info.view)
		src_info.view->Release();

	if (!src_resource)
	{
		LogInfo("StoreCommand: Failed to acquire source resource\n");
		return;
	}

	// The store parser accepts a general resource target, but readback here needs the buffer descriptor API.
	// A texture or non-buffer view resolved through GetResource must not be cast and queried as a buffer.
	D3D11_RESOURCE_DIMENSION src_dim = D3D11_RESOURCE_DIMENSION_UNKNOWN;
	src_resource->GetType(&src_dim);
	if (src_dim != D3D11_RESOURCE_DIMENSION_BUFFER) {
		LogInfo("StoreCommand: source resource is not a buffer (dimension %u)\n", static_cast<UINT>(src_dim));
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	D3D11_BUFFER_DESC src_desc = {};
	static_cast<ID3D11Buffer*>(src_resource)->GetDesc(&src_desc);

	const UINT value_index = xxmi::uint_from_float(offset_expression->evaluate(state));
	const UINT value_size = sizeof(float);

	// StoreCommand historically treats the source as a flat sequence of 4-byte values.
	// The requested offset is therefore a value index, regardless of whether the underlying buffer is structured.
	const UINT64 value_byte_offset = static_cast<UINT64>(value_index) * value_size;

	float value;

	// Prefer reading requested value from the CPU-side cache whenever it is available.
	if (TryReadValueFromCache(src_resource, value_byte_offset, value))
	{
		SetOutputValue(state, value);
		src_resource->Release();
		return;
	}

	UINT64 copy_offset = 0;
	UINT64 copy_size = 0;
	UINT value_offset = 0;

	// Calculate the GPU copy region required to retrieve the value.
	if (!CalculateCopyRegion(src_desc, value_size, value_byte_offset, &copy_offset, &copy_size, &value_offset))
	{
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	// Make sure the complete source copy region is inside the buffer.
	if (copy_offset > src_desc.ByteWidth || copy_size > src_desc.ByteWidth - copy_offset)
	{
		SetOutputValue(state, 0.0f);
		src_resource->Release();
		return;
	}

	// Fall back to GPU readback when the value is not available in the cache.
	if (ReadValueFromGPU(context, orig_context, src_resource, copy_offset, copy_size, value_offset, value))
	{
		SetOutputValue(state, value);
	}
	else
	{
		SetOutputValue(state, 0.0f);
	}

	src_resource->Release();
}

// Calculate the source copy region needed to retrieve a value from the buffer.
bool StoreCommand::CalculateCopyRegion(
	const D3D11_BUFFER_DESC& src_desc,
	const UINT value_size,
	UINT64 value_byte_offset,
	UINT64* copy_offset,
	UINT64* copy_size,
	UINT* value_offset)
{
	const bool is_structured = (src_desc.MiscFlags & D3D11_RESOURCE_MISC_BUFFER_STRUCTURED) != 0;

	if (!is_structured)
	{
		// Non-structured buffers have no structure-alignment restriction,
		// so only the requested 4-byte value needs to be copied.
		*copy_offset = value_byte_offset;
		*copy_size = value_size;
		*value_offset = 0;
		return true;
	}

	const UINT stride = src_desc.StructureByteStride;

	if (stride == 0)
		return false;

	// CopySubresourceRegion requires a structured-buffer copy region to contain complete structure elements.
	// Find the first structure touched by the requested value.
	const UINT64 first_struct_offset = (value_byte_offset / stride) * stride;

	// The requested value occupies [value_byte_offset, value_end_offset).
	const UINT64 value_end_offset = value_byte_offset + value_size;

	// Round the end of the requested value up to a structure boundary.
	// This allows the requested 4-byte value to span multiple structures when StructureByteStride is smaller than value_size.
	const UINT64 copy_end_offset = ((value_end_offset + stride - 1) / stride) * stride;

	// Copy whole structures, potentially more than one,
	// while retaining the requested value's byte offset within the copied staging data.
	*copy_offset = first_struct_offset;
	*copy_size = copy_end_offset - first_struct_offset;
	*value_offset = static_cast<UINT>(value_byte_offset - first_struct_offset);

	return true;
}

// Read a value from the source buffer through the CPU-readable staging buffer.
bool StoreCommand::ReadValueFromGPU(
	xxmi::d3d11::D3D11Context* context,
	ID3D11DeviceContext* orig_context,
	ID3D11Resource* src_resource,
	UINT64 copy_offset,
	UINT64 copy_size,
	UINT value_offset,
	float& value)
{
	D3D11_BOX box = {};
	box.left = static_cast<UINT>(copy_offset);
	box.right = static_cast<UINT>(copy_offset + copy_size);
	box.top = 0;
	box.bottom = 1;
	box.front = 0;
	box.back = 1;

	// Acquire a cached staging buffer.
	// Buffers are pooled by size and reused across calls to avoid repeated CreateBuffer() overhead.
	//
	// The staging buffer is always a linear CPU-readable buffer.
	// It does not need to be structured even when the source buffer is structured.
	//
	// Its size is the complete copy region,
	// which may contain multiple structures when the requested value crosses a structure boundary.
	ID3D11Buffer* staging = context->GetReadbackBuffer(static_cast<UINT>(copy_size));

	if (!staging)
	{
		LogInfo("StoreCommand: Failed to acquire readback buffer\n");
		return false;
	}

	// Copy the required source region into the CPU-readable staging buffer.
	orig_context->CopySubresourceRegion(staging, 0, 0, 0, 0, src_resource, 0, &box);

	// Map the staging buffer so the requested value can be read by the CPU.
	D3D11_MAPPED_SUBRESOURCE map = {};

	const HRESULT hr = orig_context->Map(staging, 0, D3D11_MAP_READ, 0, &map);

	if (FAILED(hr))
	{
		LogInfo("StoreCommand: Map(D3D11_MAP_READ) failed (hr=0x%08X)\n", hr);
		return false;
	}

	// The staging buffer starts at copy_offset in the source resource.
	// value_offset points from the beginning of the staging buffer to the requested 4-byte value.
	const uint8_t* data = static_cast<const uint8_t*>(map.pData);

	// Read the value before Unmap(),
	// since the mapped pointer becomes invalid after the staging resource is unmapped.
	memcpy(&value, data + value_offset, sizeof(float));

	orig_context->Unmap(staging, 0);

	return true;
}

// Try to read the requested value directly from the CPU-side resource cache.
// Returns false when the resource has no cached snapshot or the requested range is not fully covered by it.
bool StoreCommand::TryReadValueFromCache(ID3D11Resource* resource, UINT64 byte_offset, float& value)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	ResourceHandleInfo* handle_info = GetResourceHandleInfo(resource);

	if (!handle_info ||
		!handle_info->cached_data ||
		byte_offset > handle_info->cached_data_size ||
		sizeof(float) > handle_info->cached_data_size - byte_offset)
	{
		return false;
	}

	const uint8_t* cached_data = handle_info->GetCachedData();
	memcpy(&value, cached_data + byte_offset, sizeof(float));

	return true;
}

void StoreCommand::SetOutputValue(CommandListState* state, float value)
{
	if (var)
		var->fval = value;
	else
		pool_var.WritePoolVariable(state, value);
}
