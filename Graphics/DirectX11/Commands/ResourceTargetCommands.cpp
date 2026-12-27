// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/D3D11ParseEnvironment.h"
#include "Core/Expressions/Expressions.h"
#include "Core/FilterMatch.h"
#include "Core/Hash.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Core/Values.h"
#include "Graphics/DirectX11/Commands/CommandListInternal.h"

void ResourceCopyTarget::SetCustomResource(CustomResource* resource)
{
	static_custom_resource = resource;
}

template<typename StaticT, typename Getter>
StaticT* ResourceCopyTarget::GetPoolObject(StaticT* static_object, CommandListState* state, bool is_assignment, Getter getter)
{
	if (FollowsPoolReference())
		return getter(static_pool_index, state == nullptr, is_assignment);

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
	const float id = state ? pool_dynamic_index_expression->evaluate(state) : 0.0f;

	return getter(id, state == nullptr, is_assignment);
}

// The operand is read like any source, so a slot or a resource gives the entry its own match, nothing loaded.
xxmi::core::FilterPoolEntry* ResourceCopyTarget::MatchPoolEntry(CommandListState* state)
{
	ResourceCopyInfo info;
	ID3D11Resource* resource = member_args[0].resource->GetResource(state, &info);

	ID3D11ShaderResourceView* srv = nullptr;
	if (resource && info.view)
		info.view->QueryInterface(IID_PPV_ARGS(&srv));

	xxmi::core::FilterPoolEntry* matched = MatchFilterPoolEntry(state->mContext, custom_resource_pool->filter_entries,
		resource, srv, state->call_info);

	if (srv)
		srv->Release();

	if (info.view)
		info.view->Release();

	if (resource)
		resource->Release();

	return matched;
}

CustomResource* ResourceCopyTarget::MatchPoolResource(CommandListState* state)
{
	return static_cast<CustomResource*>(xxmi::core::FilterPoolEntries::ResourceToRead(MatchPoolEntry(state)));
}

// After "PoolFoo = ref PoolBar" the element found while parsing PoolFoo[0] is not the one to use.
bool ResourceCopyTarget::FollowsPoolReference() const
{
	return static_pool_slot != SIZE_MAX && custom_resource_pool->ResolvePool() != custom_resource_pool;
}

void ResourceCopyTarget::RecordStaticPoolAccess(const CommandListState* state, bool is_assignment, PoolElement::Type accessed_type) const
{
	// Without a state no command is running.
	if (!state || static_pool_slot == SIZE_MAX)
		return;

	// The lookup in the referenced pool records the access there.
	if (FollowsPoolReference())
		return;

	custom_resource_pool->RecordStaticAccess(static_pool_slot, is_assignment, accessed_type);
}

CustomResource* ResourceCopyTarget::GetCustomResource(CommandListState* state, bool is_assignment)
{
	if (spec.pool_match)
		return state ? MatchPoolResource(state) : custom_resource_pool->GetResource(FLT_MAX, true, false, is_assignment);

	RecordStaticPoolAccess(state, is_assignment, PoolElement::Type::Resource);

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
	RecordStaticPoolAccess(state, is_assignment, PoolElement::Type::Variable);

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

float ResourceCopyTarget::ReadPoolVariable(CommandListState* state)
{
	if (filter_entry || spec.pool_match)
		return custom_resource_pool->filter_entries.VariableToRead(spec.pool_match ? MatchPoolEntry(state) : filter_entry);

	return GetPoolVariable(state, false)->fval;
}

void ResourceCopyTarget::WritePoolVariable(CommandListState* state, float value)
{
	if (filter_entry)
		return custom_resource_pool->filter_entries.StoreVariable(*filter_entry, value);

	GetPoolVariable(state, true)->fval = value;
}

float ResourceCopyTarget::PoolElementId(CommandListState* state) const
{
	return pool_dynamic_index_expression ? pool_dynamic_index_expression->evaluate(state) : static_pool_index;
}

xxmi::BackendObject* ResourceCopyTarget::GetPoolSound(CommandListState* state)
{
	if (filter_entry || spec.pool_match)
		return static_cast<xxmi::BackendObject*>(xxmi::core::FilterPoolEntries::SoundToRead(spec.pool_match ? MatchPoolEntry(state) : filter_entry));

	return custom_resource_pool->GetSound(PoolElementId(state), false);
}

std::vector<xxmi::BackendObject*> ResourceCopyTarget::GetPoolRangeSounds(CommandListState* state)
{
	int first = 0;
	unsigned count = RangeLimit();

	if (IsRange() && !ResolveRange(state, &first, &count))
		return {};

	std::vector<xxmi::BackendObject*> sounds;
	for (unsigned i = 0; i < count; ++i) {
		if (xxmi::BackendObject* sound = custom_resource_pool->GetSound(static_cast<float>(first + static_cast<int>(i)), true))
			sounds.push_back(sound);
	}

	std::ranges::sort(sounds);
	sounds.erase(std::ranges::unique(sounds).begin(), sounds.end());

	return sounds;
}

void ResourceCopyTarget::SetPoolSound(CommandListState* state, xxmi::BackendObject* sound)
{
	if (filter_entry)
		return custom_resource_pool->filter_entries.StoreSound(*filter_entry, sound);

	if (spec.type != ResourceCopyTargetType::POOL)
		return custom_resource_pool->SetSound(PoolElementId(state), false, sound);

	const size_t pool_size = custom_resource_pool->GetPoolSize();
	for (size_t i = 0; i < pool_size; ++i)
		custom_resource_pool->SetSound(static_cast<float>(i), true, sound);
}

unsigned ResourceCopyTarget::MatchGameSlot(CommandListState *state) const
{
	const std::shared_ptr<const xxmi::core::FilterRules> rules = GetSlotFilter()->RulesSnapshot();
	ResourceCopyTarget candidate;
	candidate.spec = spec;

	return xxmi::ClosestSlot(spec.max_slot, xxmi::core::MaxDhashDistance(rules->confidence), [&](const unsigned slot) {
		ResourceCopyInfo info;
		candidate.spec.slot = slot;
		info.resource = candidate.GetResource(state, &info);
		if (!info.resource)
			return NO_FILTER_MATCH;

		// Only a t slot has a view, which is always a shader resource view.
		const unsigned distance = matched_filter_distance(state, *rules, info.resource, static_cast<ID3D11ShaderResourceView*>(info.view));

		if (info.view)
			info.view->Release();
		info.resource->Release();

		return distance;
	});
}

unsigned ResourceCopyTarget::ResolveSlot(CommandListState *state) const
{
	if (spec.game_binding && slot_filter)
		return MatchGameSlot(state);

	if (!slot_expression)
		return spec.slot;

	const float value = slot_expression->evaluate(state);
	if (value < 0 || value >= static_cast<float>(spec.max_slot)) {
		LogOverlayW(LOG_WARNING, L"Slot index %f out of range for %lcs slot type (max %u)\n", value, spec.shader_type, spec.max_slot - 1);
		return UINT_MAX;
	}
	return static_cast<unsigned>(value);
}

unsigned ResourceCopyTarget::RangeLimit() const
{
	return (spec.type == ResourceCopyTargetType::POOL) ? static_cast<unsigned>(custom_resource_pool->GetPoolSize()) : spec.max_slot;
}

bool ResourceCopyTarget::ResolveRange(CommandListState *state, int *first, unsigned *count)
{
	const float start = range_start->evaluate(state);
	const float end = range_end->evaluate(state);
	const unsigned limit = RangeLimit();

	if (!xxmi::core::ResolveRangeBounds(start, end, limit, spec.type == ResourceCopyTargetType::POOL, first, count)) {
		LogOverlayW(LOG_WARNING, L"Range [%f:%f] is invalid (limit %u)\n", start, end, limit);
		return false;
	}

	return true;
}

struct BufferRegion {
	UINT offset = 0;
	UINT size = 0;
};

// Region hashing is only applicable to vertex/index buffers where offsets define subregions of a shared resource.
// A zero size means the region cannot be computed.
static BufferRegion buffer_region(const ResourceCopyTargetType type, const CommandListState *state, const ResourceCopyInfo &info)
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

static uint32_t profiled_region_hash(const CommandListState *state, ID3D11Resource *resource, const BufferRegion &region)
{
	Profiling::State profiling_state;
	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	const uint32_t region_hash = GetRegionHash(state->mContext, static_cast<ID3D11Buffer*>(resource), region.offset, region.size);

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::region_tracking_overhead);

	return region_hash;
}

// What `o0 == 1234` compares, and what CheckTextureOverride runs:
// the [TextureOverride] sections matching a resource that has already been resolved.
void ResourceCopyTarget::MatchTextureOverrides(CommandListState *state, const ResourceCopyInfo &info, TextureOverrideMatches *matches) const
{
	ID3D11Resource *resource = info.resource;

	// For vertex and index buffers the game may pack multiple meshes into one buffer and bind them at different offsets.
	// In that case the base resource hash alone is not enough - we must use the same region data hash that IASetVertexBuffers / IASetIndexBuffer computed and stored in mCurrentVertexBuffers[] /mCurrentIndexBuffer,
	// and that the hunting overlay displays.
	// That way the hash the user copies from the overlay matches the one looked up here,
	// and ini `CheckTextureOverride` triggers [TextureOverride] sections correctly.
	if (G->resources.track_region_hashes)
	{
		const BufferRegion region = buffer_region(this->spec.type, state, info);

		// Originally, 3dmigoto has 2 methods of TextureOverride matching:
		// 1. Hash Matching - prefilter by hash, filter by call_info:
		//    stored in G->shaders_d3d11.mTextureOverrideMap (hash -> vector<TextureOverride>).
		// 2. Fuzzy Matching - prefilter by match options, filter by call_info:
		//    stored in G->shaders_d3d11.mFuzzyTextureOverrides (set<FuzzyMatchResourceDesc,
		//    FuzzyMatchResourceDescLess>).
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
			// so the per resource cache applies here too - but only its fuzzy list,
			// hash matching was done above by region_hash.
			find_fuzzy_texture_overrides_for_resource(resource, matches, state->call_info);
		}
	}
	else
	{
		find_texture_overrides_for_resource(resource, matches, state->call_info);
	}

	//COMMAND_LIST_LOG(state, "  found texture hash = %08llx\n", hash);
}

static bool find_filter_index_by_region_hash(const CommandListState *state, ID3D11Resource *resource, const BufferRegion &region, xxmi::core::FilterIndexLookup *lookup)
{
	TextureOverrideFuzzyMatches *draw_info_matches = get_fuzzy_matches_by_draw_info(state->call_info);
	if (!draw_info_matches)
		return false;

	const uint32_t region_hash = profiled_region_hash(state, resource, region);

	return find_filter_index_by_hash_from_fuzzy_matches(resource, region_hash, draw_info_matches, state->call_info, lookup);
}

// The same matches as MatchTextureOverrides, but only their winning filter_index.
// Fuzzy matches win over hash matches, so the region hash is only computed when no fuzzy match sets one.
xxmi::core::FilterIndexLookup ResourceCopyTarget::MatchFilterIndex(CommandListState *state, const ResourceCopyInfo &info) const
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
	// For backwards compatibility we use negative zero -0.0,
	// because any existing fixes that test for zero/non-zero to check if a matching [TextureOverride] is present would expect an unbound texture to never have a hash and therefore be equal to 0,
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
	const uint64_t hash = xxmi::core::HashPointer(resolved->info.resource);

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30(static_cast<uint32_t>(hash));
}

float ResourceCopyTarget::GetPoolId() const
{
	CustomResourcePool* pool = custom_resource_pool;

	if (!pool)
		return 0.0f;

	// Hash 64-bit pointer to mix bits
	const uint64_t hash = xxmi::core::HashPointer(pool->ResolvePool());

	// Encode 64-bit hash as float30 to preserve as much precision as possible at low cost.
	return xxmi::core::EncodeFloat30(static_cast<uint32_t>(hash));
}

namespace ResourcePropertyResult {

	constexpr float UNKNOWN             = -1.0f;
	constexpr float RESOURCE_NOT_FOUND  = -2.0f;
	constexpr float NOT_A_BUFFER        = -3.0f;
	constexpr float NOT_A_TEXTURE       = -4.0f;
}

static ResourceDescInfo describe_resource(ID3D11Resource *resource)
{
	ResourceDescInfo info;

	resource->GetType(&info.dimension);

	switch (info.dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
		{
			D3D11_BUFFER_DESC desc;
			static_cast<ID3D11Buffer*>(resource)->GetDesc(&desc);
			info.width = desc.ByteWidth;
			info.stride = desc.StructureByteStride;
			info.bind_flags = desc.BindFlags;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
		{
			D3D11_TEXTURE1D_DESC desc;
			static_cast<ID3D11Texture1D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = 1;
			info.array_size = desc.ArraySize;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
		{
			D3D11_TEXTURE2D_DESC desc;
			static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = desc.Height;
			info.array_size = desc.ArraySize;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
		{
			D3D11_TEXTURE3D_DESC desc;
			static_cast<ID3D11Texture3D*>(resource)->GetDesc(&desc);
			info.width = desc.Width;
			info.height = desc.Height;
			info.mip_levels = desc.MipLevels;
			info.bind_flags = desc.BindFlags;
			info.format = desc.Format;
			break;
		}
	}

	return info;
}

UINT stride_of_source(const ResourceCopyTargetType type, const ResourceCopyInfo &info)
{
	if (info.stride)
		return info.stride;

	// A shader resource or UAV slot hands over only a view:
	const ResourceDescInfo desc = describe_resource(info.resource);
	if (!desc.is_buffer() || desc.stride)
		return desc.stride;

	return dxgi_format_size(info.format != DXGI_FORMAT_UNKNOWN ? info.format : GetViewInfo(type, info.view).format);
}

// Read on the first ask, and handed to every later property of the same resolve.
const ResourceDescInfo &ResolvedResource::Description()
{
	if (!described) {
		desc = describe_resource(info.resource);
		described = true;
	}

	return desc;
}

bool ResolvedResource::FilterIndex(float *filter_index) const
{
	if (!filtered)
		return false;

	*filter_index = filter;
	return true;
}

void ResolvedResource::SetFilterIndex(float filter_index)
{
	filter = filter_index;
	filtered = true;
}

void ResolvedResource::Release()
{
	if (info.resource)
		info.resource->Release();
	if (info.view)
		info.view->Release();

	key = ResolvedResourceKey();
	info = ResourceCopyInfo();
	described = false;
	filtered = false;
}

// A run has a state of its own, so there is never a scope already open on it to share.
// The references the resolves took are dropped when the run ends.
ResolvedResourceScope::ResolvedResourceScope(CommandListState *state) :
	owner(state)
{
	owner->resolved_resources = reinterpret_cast<ResolvedResource*>(storage);
	owner->resolved_capacity = CAPACITY;
	owner->resolved_count = 0;
}

ResolvedResourceScope::~ResolvedResourceScope()
{
	for (unsigned i = 0; i < owner->resolved_count; i++)
		owner->resolved_resources[i].Release();

	owner->resolved_resources = nullptr;
	owner->resolved_capacity = 0;
	owner->resolved_count = 0;
}

// Whether resolving the target, or reading a property off it, can flush the pending binds:
// a t or cb slot is read from the pipeline unless it is a src- slot,
// and an argument such as the offset of HashRegion is an expression that may read one.
static bool resolve_may_flush(const ResourceCopyTarget &target)
{
	switch (target.spec.type) {
		case ResourceCopyTargetType::SHADER_RESOURCE:
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			if (!target.spec.game_binding)
				return true;
			break;
		case ResourceCopyTargetType::THIS_RESOURCE:
			return true;
	}

	return target.member_args[0].type != MemberArg::Type::None;
}

// Resolves the target for a property read or a filter index comparison.
// A resolve of the same resource made earlier in this run is handed back instead,
// and a new one is kept for the rest of the run.
// `local` is where a resolve goes when there is no cache to keep it in, and is the caller's to release.
ResolvedResource *ResourceCopyTarget::ResolveForProperty(CommandListState *state, ResolvedResource *local, CustomResource *custom_resource)
{
	ResolvedResource *entry = local;
	const bool custom = spec.type == ResourceCopyTargetType::CUSTOM_RESOURCE;

	// Before the entry below is taken, never inside GetResource() or while it is in use:
	// a flush empties the cache, which would release the entry under whoever holds it.
	// The pipeline cannot be bound to again until this read is over, since expressions do not bind:
	if (state && resolve_may_flush(*this))
		FlushD3D11ScriptSlots(state);

	// Resolved here rather than inside GetResource(),
	// so that a dynamic pool index is evaluated once and its element can go in the key:
	if (custom && !custom_resource)
		custom_resource = GetCustomResource(state);

	// An unassigned pool element has nothing to resolve:
	// handing it to GetResource() would evaluate its index a second time.
	if (custom && !custom_resource)
		return local;

	// A slot given as an expression or a filter is left out:
	// resolving it is GetResource()'s job,
	// and asking for it here as well would evaluate it, and repeat anything it warns about, a second time.
	// The back buffer is left out because holding a reference on it blocks ResizeBuffers(),
	// which is what forbid_view_cache already says about it.
	if (state && state->resolved_resources && !slot_expression && !slot_filter && !spec.forbid_view_cache) {
		ResolvedResourceKey key;
		key.slot = xxmi::SlotKey(spec);
		key.custom_resource = custom_resource;
		key.pool = custom_resource_pool;

		for (unsigned i = 0; i < state->resolved_count; i++) {
			if (state->resolved_resources[i].key == key)
				return &state->resolved_resources[i];
		}

		if (state->resolved_count < state->resolved_capacity) {
			entry = new (&state->resolved_resources[state->resolved_count++]) ResolvedResource();
			entry->key = key;
		}
	}

	entry->info.resource = GetResource(state, &entry->info, nullptr, custom_resource);
	return entry;
}

ResolvedResourceRead::ResolvedResourceRead(ResourceCopyTarget &target, CommandListState *state, CustomResource *custom_resource) :
	resolved(target.ResolveForProperty(state, &local, custom_resource))
{
}

ResolvedResourceRead::~ResolvedResourceRead()
{
	if (resolved == &local)
		local.Release();
}

// A custom resource answers for a property out of its own metadata,
// which lets an ini line read back what it asked for before the resource exists.
// Returns true with no metadata for ordinary targets.
// Returns false for a pool element that is not assigned yet:
// it has no metadata to answer from,
// and must not reach GetResource(), whose CUSTOM_RESOURCE case dereferences it without a null check.
bool ResourceCopyTarget::TryResolvePropertyMetadata(CommandListState *state, CustomResource **custom_resource)
{
	*custom_resource = nullptr;

	if (spec.type != ResourceCopyTargetType::CUSTOM_RESOURCE)
		return true;

	*custom_resource = GetCustomResource(state);
	return *custom_resource != nullptr;
}

// The bookkeeping every <target>->Property accessor shares:
// resolve the target, read one property off the resource,
// then release what the resolve took unless it is being kept for the rest of the run.
// A target with nothing bound reads as RESOURCE_NOT_FOUND,
// and read() returns UNKNOWN for a resource that cannot answer for the property.
template <typename ReadProperty>
float ResourceCopyTarget::ResourceProperty(CommandListState *state, ReadProperty read, CustomResource *custom_resource)
{
	ResolvedResourceRead resolved(*this, state, custom_resource);

	float ret = ResourcePropertyResult::RESOURCE_NOT_FOUND;
	if (resolved->info.resource)
		ret = read(*resolved);

	return ret;
}

// Where in the buffer the slot's contents start.
// A vertex or index buffer is offset by the draw call as well as by the bind,
// which is what the call_info is for;
// a constant buffer carries only the offset it was bound at.
UINT ResourceCopyTarget::BufferRegionOffset(CommandListState *state, const ResourceCopyInfo &info) const
{
	switch (spec.type) {
		case ResourceCopyTargetType::VERTEX_BUFFER:
			return GetVertexBufferRegionOffset(info.stride, state->call_info, info.offset);
		case ResourceCopyTargetType::INDEX_BUFFER:
			return GetIndexBufferRegionOffset(info.format, state->call_info, info.offset);
		case ResourceCopyTargetType::CONSTANT_BUFFER:
			return info.offset;
	}

	return 0;
}

// Every <target>->Property below reads from the resource description rather than from the view,
// so for a texture array or a mip level SRV they report the whole resource,
// not the part the view exposes.

float ResourceCopyTarget::GetResourceStride(CommandListState* state)
{
	// Constant Buffers have fixed stride of 16 bytes (4 x 32-bit values).
	if (spec.type == ResourceCopyTargetType::CONSTANT_BUFFER)
		return 16.0f;

	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource) {
		if (custom_resource->ini_desc.override_stride != -1)
			return static_cast<float>(custom_resource->ini_desc.override_stride);

		if (custom_resource->OverrideFormat() != static_cast<DXGI_FORMAT>(-1) &&
			custom_resource->OverrideFormat() != DXGI_FORMAT_UNKNOWN)
			return static_cast<float>(dxgi_format_size(custom_resource->OverrideFormat()));
	}

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		if (resolved.info.stride)
			return static_cast<float>(resolved.info.stride);

		const ResourceDescInfo &desc = resolved.Description();
		if (!desc.is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		// A buffer that is not structured has no stride of its own to report:
		return desc.stride ? static_cast<float>(desc.stride) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceFormat(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource) {
		if (custom_resource->OverrideFormat() != static_cast<DXGI_FORMAT>(-1) &&
			custom_resource->OverrideFormat() != DXGI_FORMAT_UNKNOWN)
			return static_cast<float>(custom_resource->OverrideFormat());

		if (custom_resource->format != DXGI_FORMAT_UNKNOWN)
			return static_cast<float>(custom_resource->format);
	}

	// The slot's own format first, then the view's, then the resource's:
	return ResourceProperty(state, [this](ResolvedResource &resolved) {
		DXGI_FORMAT format = resolved.info.format;

		if (format == DXGI_FORMAT_UNKNOWN && resolved.info.view)
			format = GetViewInfo(spec.type, resolved.info.view).format;

		if (format == DXGI_FORMAT_UNKNOWN)
			format = resolved.Description().format;

		return format == DXGI_FORMAT_UNKNOWN ? ResourcePropertyResult::UNKNOWN : static_cast<float>(format);
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceWidth(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_width != -1)
		return static_cast<float>(custom_resource->ini_desc.override_width);

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture() ? static_cast<float>(desc.width) : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceHeight(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_height != -1)
		return static_cast<float>(custom_resource->ini_desc.override_height);

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture() ? static_cast<float>(desc.height) : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceArray(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_array != -1)
		return static_cast<float>(custom_resource->ini_desc.override_array);

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		// A 3D texture has depth where the others have an array,
		// and reads as NOT_A_TEXTURE here rather than reporting one:
		const ResourceDescInfo &desc = resolved.Description();
		return desc.has_array()
			? static_cast<float>(desc.array_size) : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceMips(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->ini_desc.override_mips != -1)
		return static_cast<float>(custom_resource->ini_desc.override_mips);

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		const ResourceDescInfo &desc = resolved.Description();
		return desc.is_texture()
			? static_cast<float>(desc.mip_levels) : ResourcePropertyResult::NOT_A_TEXTURE;
	}, custom_resource);
}

// The distance counts even over the confidence limit, so scripts can read how far off a resource is.
static float filter_distance(const CommandListState* state, const ResourceFilter& filter, ID3D11Resource* resource, ID3D11View* view)
{
	ID3D11ShaderResourceView* srv = nullptr;
	if (view)
		view->QueryInterface(IID_PPV_ARGS(&srv));

	const std::shared_ptr<const xxmi::core::FilterRules> rules = filter.RulesSnapshot();

	xxmi::core::FilterResult result;
	const bool evaluated = EvaluateResourceFilter(state->mContext, *rules, resource, srv, state->call_info, result);

	if (srv)
		srv->Release();

	if (!evaluated || !(result.matched || result.has_dhash_distance))
		return ResourcePropertyResult::UNKNOWN;

	return static_cast<float>(result.dhash_distance);
}

float ResourceCopyTarget::GetResourceHammingDistance(CommandListState* state)
{
	// GetDhash() binds cs-t0.
	// Flushed before the resolve, as a flush drops cached resolves:
	FlushD3D11ScriptSlots(state);

	ResourceCopyInfo info;
	ID3D11Resource* resource = GetResource(state, &info);
	ID3D11View* view = info.view;

	float ret = ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (resource)
	{
		ret = ResourcePropertyResult::UNKNOWN;

		auto* target_ptr = member_args[0].filter.get();
		const ResourceFilter* resource_filter = target_ptr ? target_ptr->GetFilter() : nullptr;

		if (resource_filter)
			ret = filter_distance(state, *resource_filter, resource, view);
	}

	if (resource)
		resource->Release();

	if (view)
		view->Release();

	return ret;
}

// What one HASH or FILTER leaf of a Match expression needs, kept on the stack for the evaluation.
struct SlotMatchLeafArgs {
	CommandListState* state;
	const xxmi::ParsedSlotMatch& match;
	ID3D11Resource* resource;
	ID3D11ShaderResourceView* srv;
	// Read at most once, and only if a hash leaf is reached.
	uint32_t hash = 0;
	bool hash_read = false;
};

static bool match_leaf(void* context, const xxmi::core::SlotMatchNode& leaf)
{
	SlotMatchLeafArgs& leaves = *static_cast<SlotMatchLeafArgs*>(context);

	if (leaf.op == xxmi::core::SlotMatchOp::HASH) {
		if (!leaves.hash_read) {
			leaves.hash = get_hash_for_resource(leaves.resource);
			leaves.hash_read = true;
		}

		// A resource without a hash never matches one, as in a filter's match_hash.
		return leaves.hash != 0 && leaves.hash == leaf.a;
	}

	const ResourceFilter* filter = static_cast<ResourceFilter*>(leaves.match.filters[leaf.a])->ResolveFilter();
	const std::shared_ptr<const xxmi::core::FilterRules> rules = filter->RulesSnapshot();
	xxmi::core::FilterResult result;

	return EvaluateResourceFilter(leaves.state->mContext, *rules, leaves.resource, leaves.srv,
			leaves.state->call_info, result) && result.matched;
}

// 1 when the resource in the slot satisfies the expression, else 0.
// An empty slot is 0 whatever the expression says, so ~ cannot turn it into a match.
float ResourceCopyTarget::GetResourceMatch(CommandListState* state)
{
	const xxmi::ParsedSlotMatch* match = member_args[0].match.get();
	if (!match)
		return 0.0f;

	CustomResource* custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return 0.0f;

	ResolvedResourceRead resolved(*this, state, custom_resource);
	ID3D11Resource* resource = resolved->info.resource;

	ID3D11ShaderResourceView* srv = nullptr;
	if (resource && resolved->info.view)
		resolved->info.view->QueryInterface(IID_PPV_ARGS(&srv));

	SlotMatchLeafArgs leaves{ state, *match, resource, srv };
	const bool matched = xxmi::core::EvaluateSlotMatch(match->tree, resource != nullptr, { match_leaf, &leaves });

	if (srv)
		srv->Release();

	return matched ? 1.0f : 0.0f;
}

// The flags of the resource once there is one, else those it will be created with.
static D3D11_BIND_FLAG custom_resource_bind_flags(const CustomResource &custom_resource)
{
	if (custom_resource.resource)
		return static_cast<D3D11_BIND_FLAG>(describe_resource(custom_resource.resource).bind_flags);

	if (custom_resource.ini_desc.override_bind_flags != CustomResourceBindFlags::INVALID)
		return static_cast<D3D11_BIND_FLAG>(custom_resource.ini_desc.override_bind_flags);

	return custom_resource.bind_flags;
}

// Returns the D3D11_BIND_FLAGs of a resource.
D3D11_BIND_FLAG ResourceCopyTarget::GetResourceBindFlags(CommandListState *state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return static_cast<D3D11_BIND_FLAG>(0);

	if (custom_resource)
		return custom_resource_bind_flags(*custom_resource);

	// Not through ResourceProperty(): bind flags are not a float,
	// and a target with nothing bound has none, which 0 already says.
	ResolvedResourceRead resolved(*this, state, custom_resource);

	D3D11_BIND_FLAG ret = static_cast<D3D11_BIND_FLAG>(0);
	if (resolved->info.resource)
		ret = static_cast<D3D11_BIND_FLAG>(resolved->Description().bind_flags);

	return ret;
}

float ResourceCopyTarget::GetResourceSize(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	if (custom_resource && custom_resource->buf_size > 0)
		return static_cast<float>(custom_resource->buf_size);

	return ResourceProperty(state, [](ResolvedResource &resolved) {
		if (resolved.info.size)
			return static_cast<float>(resolved.info.size);

		const ResourceDescInfo &desc = resolved.Description();
		if (!desc.is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		return desc.width ? static_cast<float>(desc.width) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

// Where a buffer view starts, in bytes.
// Only a structured buffer's view has no format, and its elements are as long as the stride.
static UINT view_byte_offset(ResourceCopyTargetType type, ResolvedResource &resolved)
{
	const ViewInfo view = GetViewInfo(type, resolved.info.view);
	const UINT element_size = view.format == DXGI_FORMAT_UNKNOWN ? resolved.Description().stride : dxgi_format_size(view.format);

	return view.first_element * element_size;
}

float ResourceCopyTarget::GetResourceOffset(CommandListState* state)
{
	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		switch (spec.type) {
			case ResourceCopyTargetType::VERTEX_BUFFER:
			case ResourceCopyTargetType::INDEX_BUFFER:
			case ResourceCopyTargetType::CONSTANT_BUFFER:
				return static_cast<float>(BufferRegionOffset(state, resolved.info));
			case ResourceCopyTargetType::CUSTOM_RESOURCE:
				return static_cast<float>(resolved.info.offset);
			case ResourceCopyTargetType::SHADER_RESOURCE:
			case ResourceCopyTargetType::UNORDERED_ACCESS_VIEW:
				return static_cast<float>(view_byte_offset(spec.type, resolved));
		}

		return ResourcePropertyResult::UNKNOWN;
	});
}

float ResourceCopyTarget::GetResourceRegionHash(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		UINT region_offset = BufferRegionOffset(state, resolved.info) + xxmi::uint_from_float(member_args[0].GetValue(state));
		UINT region_size = xxmi::uint_from_float(member_args[1].GetValue(state));

		const uint32_t region_hash = GetRegionHash(state->mContext, static_cast<ID3D11Buffer*>(resolved.info.resource),
				region_offset, region_size, custom_resource);

		//LogOverlay(LOG_INFO, "^- hash=%08lx offset=%d (arg0=%d) size=%d (arg1=%d)\n", region_hash, region_offset, (UINT)member_args[0].GetValue(), region_size, (UINT)member_args[1].GetValue());

		return region_hash ? xxmi::core::EncodeFloat30(xxmi::core::HashUnsigned32(region_hash)) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetResourceSpatialHash(CommandListState* state)
{
	CustomResource *custom_resource;
	if (!TryResolvePropertyMetadata(state, &custom_resource))
		return ResourcePropertyResult::RESOURCE_NOT_FOUND;

	return ResourceProperty(state, [&](ResolvedResource &resolved) {
		if (!resolved.Description().is_buffer())
			return ResourcePropertyResult::NOT_A_BUFFER;

		UINT region_offset = BufferRegionOffset(state, resolved.info);
		// The cell coordinates below are in floats, not bytes,
		// so the byte offset has to come down to the same unit:
		region_offset /= 4;

		UINT offset_x = region_offset + xxmi::uint_from_float(member_args[0].GetValue(state));
		UINT offset_y = region_offset + xxmi::uint_from_float(member_args[1].GetValue(state));
		UINT offset_z = region_offset + xxmi::uint_from_float(member_args[2].GetValue(state));
		const float cell_size = member_args[3].GetValue(state);

		const uint32_t spatial_hash = GetSpatialHash(state->mContext, static_cast<ID3D11Buffer*>(resolved.info.resource),
				offset_x, offset_y, offset_z, cell_size, custom_resource);

		//LogOverlay(LOG_INFO, "GetResourceSpatialHash hash=%08lx x=%.3f y=%.3f z=%.3f\n", spatial_hash, member_args[0].GetValue(), member_args[1].GetValue(), member_args[2].GetValue());

		return spatial_hash ? xxmi::core::BitCastToFloat(spatial_hash) : ResourcePropertyResult::UNKNOWN;
	}, custom_resource);
}

float ResourceCopyTarget::GetPoolElementLastFrame(CommandListState* state)
{
	const CustomResource* element = GetCustomResource(state);

	// The pool template (an unassigned key) and regular resources have a negative index.
	if (!element || element->pool_index < 0)
		return ResourcePropertyResult::UNKNOWN;

	const unsigned last_frame = element->pool->GetLastUpdateFrame(static_cast<float>(element->pool_index), true);

	if (last_frame == xxmi::core::NO_UPDATE_FRAME)
		return ResourcePropertyResult::UNKNOWN;

	return static_cast<float>(last_frame);
}

void CheckTextureOverrideCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	ResourceCopyTarget *saved_this = nullptr;
	bool saved_post;
	unsigned i;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	// A range checks every slot or element in turn,
	// as the equivalent single lines would. "this" refers to the one being checked:
	int first = static_cast<int>(target.spec.slot);
	unsigned count = 1;
	if (target.IsRange() && !target.ResolveRange(state, &first, &count))
		return;

	saved_this = state->this_target;
	TextureOverrideMatches matches;
	std::optional<ResourceCopyTarget> range_target;
	for (unsigned s = 0; s < count; s++) {
		matches.clear();

		// Each slot or element of a range is checked through a local target,
		// rather than rewriting the command's own, which every context running it shares:
		range_target.reset();
		if (target.IsRange())
			range_target.emplace();
		ResourceCopyTarget &checked = target.IsRange() ? *range_target : target;

		if (target.spec.evaluation_mode == ResourceCopyTargetEvaluationMode::POOL_RANGE) {
			// Range bounds are element indices on every pool type,
			// and checking an element does not count as updating it:
			CustomResource *element = pool_element(target.custom_resource_pool, first, s, false);

			range_target->spec.type = ResourceCopyTargetType::CUSTOM_RESOURCE;
			range_target->SetCustomResource(element);
			COMMAND_LIST_LOG(state, "  checktextureoverride = %S\n", element ? element->name.c_str() : L"null");
		} else if (target.IsRange()) {
			range_target->spec.type = target.spec.type;
			range_target->spec.shader_type = target.spec.shader_type;
			range_target->spec.slot = static_cast<unsigned>(first) + s;
			range_target->spec.game_binding = target.spec.game_binding;
			if (G->analysis.analyse_frame || gLogDebug)
				COMMAND_LIST_LOG(state, "  checktextureoverride = %s\n", slot_log_name(*range_target, range_target->spec.slot).c_str());
		}

		// A "this" resolved for the previous target would answer for this one:
		invalidate_resolved_resources(state);
		state->this_target = &checked;
		checked.FindTextureOverrides(state, nullptr, &matches);

		if (run_pre_and_post_together) {
			saved_post = state->post;
			state->post = false;
			for (i = 0; i < matches.size(); i++)
				RunD3D11Script(&matches[i]->command_list, state);
			state->post = true;
			for (i = 0; i < matches.size(); i++)
				RunD3D11Script(&matches[i]->post_command_list, state);
			state->post = saved_post;
		} else {
			for (i = 0; i < matches.size(); i++) {
				if (state->post)
					RunD3D11Script(&matches[i]->post_command_list, state);
				else
					RunD3D11Script(&matches[i]->command_list, state);
			}
		}
	}

	invalidate_resolved_resources(state);
	state->this_target = saved_this;
}

bool CheckTextureOverrideCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	if (run_pre_and_post_together)
		return (ignore_cto_pre && ignore_cto_post);

	if (post)
		return ignore_cto_post;
	return ignore_cto_pre;
}
