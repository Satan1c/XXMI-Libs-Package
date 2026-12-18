// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandArgumentReader.h"
#include "CommandListLog.h"
#include "../../../Core/Expressions/Operators.h"
#include "../../../Core/CacheReadTypes.h"
#include "../../../Core/FilterIndexLookup.h"
#include "../../../Core/Hash.h"
#include "D3D11Operands.h"

#include <DDSTextureLoader.h>
#include <algorithm>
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


#pragma region ResourceCopyTarget

void ResourceCopyTarget::SetCustomResource(CustomResource* resource)
{
	static_custom_resource = resource;
}

template<typename StaticT, typename Getter>
StaticT* ResourceCopyTarget::GetPoolObject(StaticT* static_object, CommandListState* state, bool is_assignment, Getter getter)
{
	// Default hot path for non-pool object or for pool object with static indexing (e.g. PoolFoo[0]).
	if (static_object)
		return static_object;

	// ResourceCopyTarget without both static object and `pool_dynamic_index_expression` must be a pool.
	if (!pool_dynamic_index_expression) {
		if (spec.type != ResourceCopyTargetType::POOL)
			return nullptr;
			//LogOverlayW(LOG_DIRE, L"BUG: GetPoolObject called for non-pool ResourceCopyTarget (type=%ls, mode=%ls) without static pool object or dynamic pool index, falling back to plugging pool object template\n",
			//	lookup_enum_name(ResourceCopyTargetTypeNames, type), lookup_enum_name(ResourceCopyTargetEvaluationModeNames, evaluation_mode));
		// Request a pool object template via pool proxy chain.
		return getter(FLT_MAX, true, is_assignment);
	}

	// Pool object with dynamic indexing (e.g. PoolFoo[$id])
	float id = state ? pool_dynamic_index_expression->evaluate(state) : 0.0f;

	return getter(id, state == nullptr, is_assignment);
}

CustomResource* ResourceCopyTarget::GetCustomResource(CommandListState* state, bool is_assignment)
{
	return GetPoolObject(
		static_custom_resource,
		state,
		is_assignment,
		[this](float id, bool template_lookup, bool assign)
		{ 
			return custom_resource_pool->GetResource(id, template_lookup, false, assign); 
		}
	);
}

CommandListVariable* ResourceCopyTarget::GetPoolVariable(CommandListState* state, bool is_assignment)
{
	return GetPoolObject(
		static_pool_variable,
		state,
		is_assignment,
		[this](float id, bool template_lookup, bool assign)
		{ 
			return custom_resource_pool->GetVariable(id, template_lookup, false, assign);
		}
	);
}

unsigned ResourceCopyTarget::ResolveSlot(CommandListState *state)
{
	if (!slot_expression)
		return spec.slot;

	float value = slot_expression->evaluate(state);
	if (value < 0 || value >= (float)spec.max_slot) {
		LogOverlayW(LOG_WARNING, L"Slot index %f out of range for %lcs slot type (max %u)\n", value, spec.shader_type, spec.max_slot - 1);
		return UINT_MAX;
	}
	return (unsigned)value;
}

unsigned ResourceCopyTarget::RangeLimit()
{
	return (spec.type == ResourceCopyTargetType::POOL) ? (unsigned)custom_resource_pool->GetPoolSize() : spec.max_slot;
}

bool ResourceCopyTarget::ResolveRange(CommandListState *state, int *first, unsigned *count)
{
	float start = range_start->evaluate(state);
	float end = range_end->evaluate(state);
	unsigned limit = RangeLimit();
	bool valid;

	if (spec.type == ResourceCopyTargetType::POOL) {
		// Pool indices wrap like PoolFoo[-1], so only the size is bounded.
		// The size is checked on the truncated indices that count is taken from:
		// [0.9:4.5] spans less than 4 as floats, yet 5 elements as indices.
		valid = end >= start && (float)((int)end - (int)start) < (float)limit;
	} else {
		valid = start >= 0 && end >= start && end < (float)limit;
	}

	if (!valid) {
		LogOverlayW(LOG_WARNING, L"Range [%f:%f] is invalid (limit %u)\n", start, end, limit);
		return false;
	}

	*first = (int)start;
	*count = (unsigned)((int)end - (int)start + 1);
	return true;
}


struct BufferRegion {
	UINT offset = 0;
	UINT size = 0;
};

// Region hashing is only applicable to vertex/index buffers where offsets define subregions of a shared resource.
// A zero size means the region cannot be computed.
static BufferRegion buffer_region(ResourceCopyTargetType type, CommandListState *state, const ResourceCopyInfo &info)
{
	BufferRegion region;

	switch (type) {
		case ResourceCopyTargetType::VERTEX_BUFFER:
			region.offset = GetVertexBufferRegionOffset(info.stride, state->call_info, info.offset);
			region.size = GetVertexBufferRegionSize(info.stride, state->call_info);
			break;

		case ResourceCopyTargetType::INDEX_BUFFER:
			region.offset = GetIndexBufferRegionOffset(info.format, state->call_info, info.offset);
			region.size = GetIndexBufferRegionSize(info.format, state->call_info);
			break;
	}

	return region;
}

static uint32_t profiled_region_hash(CommandListState *state, ID3D11Resource *resource, const BufferRegion &region)
{
	Profiling::State profiling_state;
	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	const uint32_t region_hash = GetRegionHash(state->mContext, (ID3D11Buffer*)resource, region.offset, region.size);

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::region_tracking_overhead);

	return region_hash;
}

// What `o0 == 1234` compares, and what CheckTextureOverride runs:
// the [TextureOverride] sections matching a resource that has already been resolved.
void ResourceCopyTarget::MatchTextureOverrides(CommandListState *state, const ResourceCopyInfo &info, TextureOverrideMatches *matches)
{
	ID3D11Resource *resource = info.resource;

	// For vertex and index buffers the game may pack multiple meshes into one buffer and bind them at different offsets.
	// In that case the base resource hash alone is not enough – we must use the same region data hash that IASetVertexBuffers / IASetIndexBuffer computed and stored in mCurrentVertexBuffers[] /mCurrentIndexBuffer,
	// and that the hunting overlay displays. That way the hash the user copies from the overlay matches the one looked up here,
	// and ini `CheckTextureOverride` triggers [TextureOverride] sections correctly.
	if (G->resources.track_region_hashes)
	{
		const BufferRegion region = buffer_region(this->spec.type, state, info);

		// Originally, 3dmigoto has 2 methods of TextureOverride matching:
		// 1. Hash Matching - prefilter by hash, filter by call_info: stored in G->shaders_d3d11.mTextureOverrideMap (hash -> vector<TextureOverride>).
		// 2. Fuzzy Matching - prefilter by match options, filter by call_info: stored in G->shaders_d3d11.mFuzzyTextureOverrides (set<FuzzyMatchResourceDesc, FuzzyMatchResourceDescLess>).
		// Those methods cannot be used for SAME TextureOverride - if hash is defined, fuzzy match options will be ignored by INI parser.
		if (!region.size) 
		{
			// Resource isn't index or vertex buffer, or region size cannot be computed.
			// Fallback to original behavior. 
			// Run Hash Matching and Fuzzy Matching.
			find_texture_overrides_for_resource(resource, matches, state->call_info);
		} 
		else 
		{
			// For region hashes we need another method - prefilter by call_info, filter by hash.
			// This path has higher CPU cost than Hash Matching, but it's still WAY cheaper than to region-hash every IB or VB.

			// Prefilter TextureOverride sections from G->shaders_d3d11.mTextureOverrideMap by call_info.
			TextureOverrideFuzzyMatches* draw_info_matches = get_fuzzy_matches_by_draw_info(state->call_info);

			uint32_t region_hash = 0;

			// Filter prefiltering results by hash.
			if (draw_info_matches) {
				region_hash = profiled_region_hash(state, resource, region);

				// Run Hash Matching.
				if (region_hash) {
					// By region hash.
					find_texture_overrides_by_hash_from_fuzzy_matches(region_hash, draw_info_matches, matches, state->call_info);
				} else {
					// By full resource hash.
					find_texture_overrides_for_resource_by_hash_from_fuzzy_matches(resource, draw_info_matches, matches, state->call_info);
				}
			}

			// Run Fuzzy Matching. Fuzzy candidates depend on the resource description only, not on the region,
			// so the per resource cache applies here too - but only its fuzzy list, hash matching was done above by region_hash.
			find_fuzzy_texture_overrides_for_resource(resource, matches, state->call_info);
		}
	}
	else
	{
		find_texture_overrides_for_resource(resource, matches, state->call_info);
	}

	//COMMAND_LIST_LOG(state, "  found texture hash = %08llx\n", hash);
}

static bool find_filter_index_by_region_hash(CommandListState *state, ID3D11Resource *resource, const BufferRegion &region, xxmi::core::FilterIndexLookup *lookup)
{
	TextureOverrideFuzzyMatches *draw_info_matches = get_fuzzy_matches_by_draw_info(state->call_info);
	if (!draw_info_matches)
		return false;

	const uint32_t region_hash = profiled_region_hash(state, resource, region);

	return find_filter_index_by_hash_from_fuzzy_matches(resource, region_hash, draw_info_matches, state->call_info, lookup);
}

// The same matches as MatchTextureOverrides, but only their winning filter_index.
// Fuzzy matches win over hash matches, so the region hash is only computed when no fuzzy match sets one.
xxmi::core::FilterIndexLookup ResourceCopyTarget::MatchFilterIndex(CommandListState *state, const ResourceCopyInfo &info)
{
	ID3D11Resource *resource = info.resource;
	BufferRegion region;

	if (G->resources.track_region_hashes)
		region = buffer_region(this->spec.type, state, info);

	if (!region.size)
		return find_texture_override_filter_index_for_resource(resource, state->call_info);

	return xxmi::core::FindFilterIndex(
		[&](xxmi::core::FilterIndexLookup &lookup) { return find_fuzzy_filter_index_for_resource(resource, state->call_info, &lookup); },
		[&](xxmi::core::FilterIndexLookup &lookup) { return find_filter_index_by_region_hash(state, resource, region, &lookup); });
}

// `o0 == 1234`: the filter_index of the [TextureOverride] matching whatever this target holds.
// Worked out on the first comparison of a run and reused by the rest,
// since the matching costs a handle info lookup, the global lock and a walk of the resource's candidates.
float ResourceCopyTarget::TextureFilterIndex(CommandListState *state)
{
	ResolvedResourceRead resolved(*this, state);
	float filter_index;

	if (resolved->FilterIndex(&filter_index))
		return filter_index;

	// If there is no resource bound we want to return a special value that is distinct from simply not finding a texture override section.
	// For backwards compatibility we use negative zero -0.0, because any existing fixes that test for zero/non-zero to check if a matching [TextureOverride] is present would expect an unbound texture to never have a hash and therefore be equal to 0,
	// and -0.0 *is* equal to +0, so these will continue to work. To explicitly test for an unassigned resource,
	// use this HLSL to reinterpret the values as integers and check the sign bit:
	//
	// if (asint(IniParams[0].x) == asint(-0.0)) { ... }
	//
	filter_index = -0.0f;

	if (resolved->info.resource) {
		filter_index = MatchFilterIndex(state, resolved->info).Value();
	}

	resolved->SetFilterIndex(filter_index);

	return filter_index;
}

float ResourceCopyTarget::GetResourceId(CommandListState* state)
{
	ResolvedResourceRead resolved(*this, state);

	if (!resolved->info.resource)
		return 0.0f;

	// Hash 64-bit pointer to mix bits
	uint64_t hash = xxmi::core::HashPointer(resolved->info.resource);

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30((uint32_t)hash);
}

float ResourceCopyTarget::GetPoolId()
{
	CustomResourcePool* pool = custom_resource_pool;

	if (!pool)
		return 0.0f;

	// Hash 64-bit pointer to mix bits
	uint64_t hash = xxmi::core::HashPointer(pool->ResolvePool());

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30((uint32_t)hash);
}

#pragma endregion ResourceCopyTarget
