#include "Graphics/DirectX11/Resources/ResourceHash.h"
#include <wrl/client.h>
#include "Core/ResourceRegions.h"
#include "Core/Hash.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/util.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Overlay.h"
#include <DirectXTex.h>

namespace {

struct FilterDhashQuery {
	xxmi::d3d11::D3D11Context *context;
	ID3D11Resource *resource;
	ID3D11View *view;
};

}

static bool get_filter_dhash(void *context, uint64_t &dhash)
{
	const FilterDhashQuery *query = static_cast<const FilterDhashQuery *>(context);
	return GetDhash(query->context, query->resource, G->resources.dhash_mip_size, G->resources.dhash_allow_rehash, dhash, query->view);
}

bool EvaluateResourceFilter(xxmi::d3d11::D3D11Context *context, const xxmi::core::FilterRules &rules, ID3D11Resource *resource,
		ID3D11ShaderResourceView *view, const DrawCallInfo *call_info, xxmi::core::FilterResult &result)
{
	xxmi::core::FilterResource described;
	if (!resource || !describe_for_filter(resource, view, described))
		return false;

	if (!rules.hashes.empty())
		described.hash = get_hash_for_resource(resource);

	const xxmi::core::DrawCallCounts counts = call_info ? to_draw_counts(call_info) : xxmi::core::DrawCallCounts();
	FilterDhashQuery query = {context, resource, view};
	const xxmi::core::DhashSource dhash_source = {get_filter_dhash, &query};

	result = xxmi::core::EvaluateFilter(rules, described, call_info ? &counts : nullptr, fuzzy_resolution(), dhash_source);
	return true;
}

xxmi::core::FilterPoolEntry *MatchFilterPoolEntry(xxmi::d3d11::D3D11Context *context, xxmi::core::FilterPoolEntries &entries,
		ID3D11Resource *resource, ID3D11ShaderResourceView *view, const DrawCallInfo *call_info)
{
	if (entries.Size() == 0)
		return nullptr;

	xxmi::core::FilterPoolProbe probe;
	if (!resource || !describe_for_filter(resource, view, probe.resource))
		return nullptr;

	probe.has_resource = true;
	probe.resource.hash = get_hash_for_resource(resource);

	const xxmi::core::DrawCallCounts counts = call_info ? to_draw_counts(call_info) : xxmi::core::DrawCallCounts();
	probe.draw = call_info ? &counts : nullptr;
	probe.resolution = fuzzy_resolution();

	FilterDhashQuery query = {context, resource, view};
	probe.dhash = {get_filter_dhash, &query};

	return entries.Match(probe);
}

TextureOverrideFuzzyMatches* get_fuzzy_matches_by_draw_info(const DrawCallInfo* call_info)
{
	if (!call_info)
		return nullptr;

	if (call_info->IndexCount)
	{
		const auto it = G->shaders_d3d11.mTextureOverrideDrawIndexMap.find(call_info->IndexCount);

		if (it != G->shaders_d3d11.mTextureOverrideDrawIndexMap.end()) {
			return &it->second;
		}
	}
	else if (call_info->VertexCount)
	{
		const auto it = G->shaders_d3d11.mTextureOverrideDrawVertexMap.find(call_info->VertexCount);

		if (it != G->shaders_d3d11.mTextureOverrideDrawVertexMap.end()){
			return &it->second;
		}
	}

	return nullptr;
}

void find_texture_overrides_by_hash_from_fuzzy_matches(uint32_t hash, TextureOverrideFuzzyMatches* fuzzy_matches, TextureOverrideMatches* matches, DrawCallInfo* call_info)
{
	TextureOverrideFuzzyMatches::iterator it;

	for (it = fuzzy_matches->begin(); it != fuzzy_matches->end(); ++it) {
		if (it->hash == hash && matches_draw_info(it->texture_override, call_info)) {
			matches->push_back(it->texture_override);
		}
	}
}

void find_texture_overrides_for_resource_by_hash_from_fuzzy_matches(ID3D11Resource* resource, TextureOverrideFuzzyMatches* fuzzy_matches, TextureOverrideMatches* matches, DrawCallInfo* call_info)
{
	const uint32_t hash = get_hash_for_resource(resource);
	if (!hash)
		return;

	find_texture_overrides_by_hash_from_fuzzy_matches(hash, fuzzy_matches, matches, call_info);
}

// find_texture_overrides_for_desc without the draw context filter, for caching:
template <typename DescType>
static void collect_fuzzy_texture_overrides_for_desc(const DescType *desc, std::vector<TextureOverride*> *out)
{
	FuzzyTextureOverrides::iterator i;
	Profiling::State profiling_state;

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		Profiling::texture_override_fuzzy_match_overhead.count++;
		Profiling::start(&profiling_state);
	}

	for (i = G->shaders_d3d11.mFuzzyTextureOverrides.begin(); i != G->shaders_d3d11.mFuzzyTextureOverrides.end(); i++) {
		if ((*i)->matches(desc))
			out->push_back((*i)->texture_override);
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		Profiling::end(&profiling_state, &Profiling::texture_override_fuzzy_match_overhead);
		if (!out->empty())
			Profiling::texture_override_fuzzy_match_overhead.hits++;
	}
}

static void collect_fuzzy_texture_overrides_for_resource(ID3D11Resource *resource, std::vector<TextureOverride*> *out)
{
	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);
	switch (dimension) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
		{
			D3D11_BUFFER_DESC desc;
			(static_cast<ID3D11Buffer*>(resource))->GetDesc(&desc);
			return collect_fuzzy_texture_overrides_for_desc(&desc, out);
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
		{
			D3D11_TEXTURE1D_DESC desc;
			(static_cast<ID3D11Texture1D*>(resource))->GetDesc(&desc);
			return collect_fuzzy_texture_overrides_for_desc(&desc, out);
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
		{
			D3D11_TEXTURE2D_DESC desc;
			(static_cast<ID3D11Texture2D*>(resource))->GetDesc(&desc);
			return collect_fuzzy_texture_overrides_for_desc(&desc, out);
		}
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
		{
			D3D11_TEXTURE3D_DESC desc;
			(static_cast<ID3D11Texture3D*>(resource))->GetDesc(&desc);
			return collect_fuzzy_texture_overrides_for_desc(&desc, out);
		}
	}
}

void InvalidateTextureOverrideCandidates()
{
	EnterCriticalSectionPretty(&G->locks.mResourcesLock);

	for (auto &entry : G->resources_d3d11.mResources) {
		entry.second.texture_override_candidates_valid = false;
		entry.second.texture_override_candidates.hash_matches = nullptr;
		entry.second.texture_override_candidates.fuzzy_matches.clear();
	}

	LeaveCriticalSection(&G->locks.mResourcesLock);
}

// Must be called with G->locks.mCriticalSection held, and the returned candidates read before releasing it:
// they are built and stored in ResourceHandleInfo here,
// so concurrent draws on deferred contexts must not race on them.
//
// hash_matches is keyed on the whole-resource hash (handle_info->hash),
// so it is only valid for lookups by that hash. Region hash lookups
// (a vertex or index buffer shared by several meshes,
// see track_region_hashes) do their own hash matching by region_hash and only use fuzzy_matches from here,
// which depend on the resource description alone and are therefore the same for every region of the buffer.
TextureOverrideCandidates* get_texture_override_candidates(ID3D11Resource *resource)
{
	ResourceHandleInfo *handle_info = GetResourceHandleInfo(resource);
	if (!handle_info)
		return nullptr;

	TextureOverrideCandidates *candidates = &handle_info->texture_override_candidates;

	if (!handle_info->texture_override_candidates_valid) {
		if (!G->shaders_d3d11.mFuzzyTextureOverrides.empty())
			collect_fuzzy_texture_overrides_for_resource(resource, &candidates->fuzzy_matches);

		handle_info->texture_override_candidates_valid = true;
		handle_info->texture_override_hash = handle_info->hash + 1; // force rebuild below
	}

	if (handle_info->texture_override_hash != handle_info->hash) {
		candidates->hash_matches = nullptr;

		if (handle_info->hash && !G->shaders_d3d11.mTextureOverrideMap.empty()) {
			const TextureOverrideMap::iterator i = lookup_textureoverride(handle_info->hash);
			if (i != G->shaders_d3d11.mTextureOverrideMap.end())
				candidates->hash_matches = &i->second;
		}

		handle_info->texture_override_hash = handle_info->hash;
	}

	return candidates;
}

// Fuzzy (match_*) matching only, from the per resource cache.
// Used by the region hash path,
// which has already done its hash matching by region_hash and must not use the cached whole-resource hash_matches.
void find_fuzzy_texture_overrides_for_resource(ID3D11Resource *resource, TextureOverrideMatches *matches, DrawCallInfo *call_info)
{
	if (G->shaders_d3d11.mFuzzyTextureOverrides.empty())
		return;

	Profiling::State profiling_state;
	size_t matches_before = 0;
	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		matches_before = matches->size();
		Profiling::texture_override_candidates_lookup_overhead.count++;
		Profiling::start(&profiling_state);
	}

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	const TextureOverrideCandidates *candidates = get_texture_override_candidates(resource);
	if (candidates) {
		for (TextureOverride *to : candidates->fuzzy_matches) {
			if (matches_draw_info(to, call_info))
				matches->push_back(to);
		}
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		Profiling::end(&profiling_state, &Profiling::texture_override_candidates_lookup_overhead);
		if (matches->size() > matches_before)
			Profiling::texture_override_candidates_lookup_overhead.hits++;
	}
}

template <typename DescType>
static void find_texture_overrides_for_desc(const DescType *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info)
{
	FuzzyTextureOverrides::iterator i;
	Profiling::State profiling_state;
	size_t matches_before = 0;

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		matches_before = matches->size();
		Profiling::texture_override_fuzzy_match_overhead.count++;
		Profiling::start(&profiling_state);
	}

	for (i = G->shaders_d3d11.mFuzzyTextureOverrides.begin(); i != G->shaders_d3d11.mFuzzyTextureOverrides.end(); i++) {
		if ((*i)->matches(desc) && matches_draw_info((*i)->texture_override, call_info))
			matches->push_back((*i)->texture_override);
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		Profiling::end(&profiling_state, &Profiling::texture_override_fuzzy_match_overhead);
		if (matches->size() > matches_before)
			Profiling::texture_override_fuzzy_match_overhead.hits++;
	}
}

template <typename DescType>
void find_texture_overrides(uint32_t hash, const DescType *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info)
{
	find_texture_override_for_hash(hash, matches, call_info);
	if (!matches->empty()) {
		// If we got a result it was matched by hash - that's an exact match and we don't process any fuzzy matches
		return;
	}

	find_texture_overrides_for_desc(desc, matches, call_info);
}
// Explicit template expansion is necessary to generate these functions for the compiler to generate them so they can be used from other source files:
template void find_texture_overrides<D3D11_BUFFER_DESC>(uint32_t hash, const D3D11_BUFFER_DESC *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info);
template void find_texture_overrides<D3D11_TEXTURE1D_DESC>(uint32_t hash, const D3D11_TEXTURE1D_DESC *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info);
template void find_texture_overrides<D3D11_TEXTURE2D_DESC>(uint32_t hash, const D3D11_TEXTURE2D_DESC *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info);
template void find_texture_overrides<D3D11_TEXTURE3D_DESC>(uint32_t hash, const D3D11_TEXTURE3D_DESC *desc, TextureOverrideMatches *matches, DrawCallInfo *call_info);

void find_texture_overrides_for_resource(ID3D11Resource *resource, TextureOverrideMatches *matches, DrawCallInfo *call_info)
{
	if (G->shaders_d3d11.mTextureOverrideMap.empty() && G->shaders_d3d11.mFuzzyTextureOverrides.empty())
		return;

	Profiling::State profiling_state;
	size_t matches_before = 0;
	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		matches_before = matches->size();
		Profiling::texture_override_candidates_lookup_overhead.count++;
		Profiling::start(&profiling_state);
	}

	// Hash matches first, then fuzzy matches, as the uncached lookup did.
	// Resources without handle info (custom resources, back buffer,
	// shared resources) have no candidates and match nothing:
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	const TextureOverrideCandidates *candidates = get_texture_override_candidates(resource);
	if (candidates) {
		if (candidates->hash_matches) {
			for (TextureOverride &to : *candidates->hash_matches) {
				if (matches_draw_info(&to, call_info))
					matches->push_back(&to);
			}
		}
		for (TextureOverride *to : candidates->fuzzy_matches) {
			if (matches_draw_info(to, call_info))
				matches->push_back(to);
		}
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);

	if (Profiling::mode == Profiling::Mode::SUMMARY) {
		Profiling::end(&profiling_state, &Profiling::texture_override_candidates_lookup_overhead);
		if (matches->size() > matches_before)
			Profiling::texture_override_candidates_lookup_overhead.hits++;
	}
}

// Counted like the match list lookups above, with a hit when any candidate matched.
static void start_candidates_lookup_profiling(Profiling::State *profiling_state)
{
	if (Profiling::mode != Profiling::Mode::SUMMARY)
		return;

	Profiling::texture_override_candidates_lookup_overhead.count++;
	Profiling::start(profiling_state);
}

static void end_candidates_lookup_profiling(Profiling::State *profiling_state, const bool matched)
{
	if (Profiling::mode != Profiling::Mode::SUMMARY)
		return;

	Profiling::end(profiling_state, &Profiling::texture_override_candidates_lookup_overhead);
	if (matched)
		Profiling::texture_override_candidates_lookup_overhead.hits++;
}

static bool scan_fuzzy_filter_index(TextureOverrideCandidates *candidates, DrawCallInfo *call_info, xxmi::core::FilterIndexLookup *lookup)
{
	return lookup->ScanBackwards(candidates->fuzzy_matches,
		[call_info](TextureOverride *to) { return matches_draw_info(to, call_info); },
		[](const TextureOverride *to) { return to->filter_index; });
}

static bool scan_hash_filter_index(const TextureOverrideCandidates *candidates, DrawCallInfo *call_info, xxmi::core::FilterIndexLookup *lookup)
{
	if (!candidates->hash_matches)
		return false;

	return lookup->ScanBackwards(*candidates->hash_matches,
		[call_info](TextureOverride &to) { return matches_draw_info(&to, call_info); },
		[](const TextureOverride &to) { return to.filter_index; });
}

xxmi::core::FilterIndexLookup find_texture_override_filter_index_for_resource(ID3D11Resource *resource, DrawCallInfo *call_info)
{
	xxmi::core::FilterIndexLookup lookup;

	if (G->shaders_d3d11.mTextureOverrideMap.empty() && G->shaders_d3d11.mFuzzyTextureOverrides.empty())
		return lookup;

	Profiling::State profiling_state;
	start_candidates_lookup_profiling(&profiling_state);

	// Same candidates and same lock as find_texture_overrides_for_resource:
	// resources without handle info match nothing.
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	TextureOverrideCandidates *candidates = get_texture_override_candidates(resource);
	if (candidates) {
		lookup = xxmi::core::FindFilterIndex(
			[&](xxmi::core::FilterIndexLookup &l) { return scan_fuzzy_filter_index(candidates, call_info, &l); },
			[&](xxmi::core::FilterIndexLookup &l) { return scan_hash_filter_index(candidates, call_info, &l); });
	}
	LeaveCriticalSection(&G->locks.mCriticalSection);

	end_candidates_lookup_profiling(&profiling_state, lookup.any_match);

	return lookup;
}

bool find_fuzzy_filter_index_for_resource(ID3D11Resource *resource, DrawCallInfo *call_info, xxmi::core::FilterIndexLookup *lookup)
{
	if (G->shaders_d3d11.mFuzzyTextureOverrides.empty())
		return false;

	bool found = false;

	Profiling::State profiling_state;
	start_candidates_lookup_profiling(&profiling_state);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	TextureOverrideCandidates *candidates = get_texture_override_candidates(resource);
	if (candidates)
		found = scan_fuzzy_filter_index(candidates, call_info, lookup);
	LeaveCriticalSection(&G->locks.mCriticalSection);

	end_candidates_lookup_profiling(&profiling_state, lookup->any_match);

	return found;
}

bool find_filter_index_by_hash_from_fuzzy_matches(ID3D11Resource *resource, const uint32_t region_hash, TextureOverrideFuzzyMatches *fuzzy_matches, DrawCallInfo *call_info, xxmi::core::FilterIndexLookup *lookup)
{
	// Same fallback as the full lookup: no region hash, match by the resource hash.
	const uint32_t hash = region_hash ? region_hash : get_hash_for_resource(resource);
	if (!hash)
		return false;

	return lookup->ScanBackwards(*fuzzy_matches,
		[hash, call_info](const TextureOverrideFuzzyMatch &m) { return m.hash == hash && matches_draw_info(m.texture_override, call_info); },
		[](const TextureOverrideFuzzyMatch &m) { return m.texture_override->filter_index; });
}

bool FuzzyMatchResourceDescLess::operator() (const std::shared_ptr<FuzzyMatchResourceDesc> &lhs, const std::shared_ptr<FuzzyMatchResourceDesc> &rhs) const
{
	return TextureOverrideLess(*lhs->texture_override, *rhs->texture_override);
}

// Fuzzy Texture Override Matching Support

// The matching logic lives in Core/FuzzyMatch.h/.cpp.
// The backend keeps the COM-coupled wrapper, FuzzyMatchResourceDesc.
// Its per-dimension matches() overloads convert D3D11_*_DESC to the core POD view.

// Convert a D3D11 resource description into the core POD the matcher reads.
// The field set mirrors what eval_field and check_common_*_fields consume.
template <typename DescType>
static xxmi::core::FuzzyResourceDesc to_fuzzy_desc(const DescType *desc);

static xxmi::core::FuzzyResourceDesc to_fuzzy_desc(const D3D11_BUFFER_DESC *desc)
{
	xxmi::core::FuzzyResourceDesc d;
	d.Usage = desc->Usage;
	d.BindFlags = desc->BindFlags;
	d.CPUAccessFlags = desc->CPUAccessFlags;
	d.MiscFlags = desc->MiscFlags;
	d.ByteWidth = desc->ByteWidth;
	d.StructureByteStride = desc->StructureByteStride;
	return d;
}

static xxmi::core::FuzzyResourceDesc to_fuzzy_desc(const D3D11_TEXTURE1D_DESC *desc)
{
	xxmi::core::FuzzyResourceDesc d;
	d.Usage = desc->Usage;
	d.BindFlags = desc->BindFlags;
	d.CPUAccessFlags = desc->CPUAccessFlags;
	d.MiscFlags = desc->MiscFlags;
	d.MipLevels = desc->MipLevels;
	d.Format = desc->Format;
	d.Width = desc->Width;
	d.ArraySize = desc->ArraySize;
	return d;
}

static xxmi::core::FuzzyResourceDesc to_fuzzy_desc(const D3D11_TEXTURE2D_DESC *desc)
{
	xxmi::core::FuzzyResourceDesc d;
	d.Usage = desc->Usage;
	d.BindFlags = desc->BindFlags;
	d.CPUAccessFlags = desc->CPUAccessFlags;
	d.MiscFlags = desc->MiscFlags;
	d.MipLevels = desc->MipLevels;
	d.Format = desc->Format;
	d.Width = desc->Width;
	d.Height = desc->Height;
	d.ArraySize = desc->ArraySize;
	d.SampleDesc_Count = desc->SampleDesc.Count;
	d.SampleDesc_Quality = desc->SampleDesc.Quality;
	return d;
}

static xxmi::core::FuzzyResourceDesc to_fuzzy_desc(const D3D11_TEXTURE3D_DESC *desc)
{
	xxmi::core::FuzzyResourceDesc d;
	d.Usage = desc->Usage;
	d.BindFlags = desc->BindFlags;
	d.CPUAccessFlags = desc->CPUAccessFlags;
	d.MiscFlags = desc->MiscFlags;
	d.MipLevels = desc->MipLevels;
	d.Format = desc->Format;
	d.Width = desc->Width;
	d.Height = desc->Height;
	d.Depth = desc->Depth;
	return d;
}

// The injected resolution source:
// the two fields eval_field reads from G->runtime.mResolutionInfo.
// Kept as int so the -1 default converts to UINT_MAX exactly as the old direct global read did.
xxmi::core::FuzzyResolution fuzzy_resolution()
{
	return xxmi::core::FuzzyResolution(G->runtime.mResolutionInfo.width,
			G->runtime.mResolutionInfo.height);
}

FuzzyMatchResourceDesc::FuzzyMatchResourceDesc(const std::wstring section)
{
	// TODO: Statically contain this once we sort out our header files:
	texture_override = new TextureOverride();
	texture_override->ini_section = section;
}

FuzzyMatchResourceDesc::~FuzzyMatchResourceDesc()
{
	delete texture_override;
}

bool FuzzyMatchResourceDesc::matches(const D3D11_BUFFER_DESC *desc) const
{
	return FuzzyResourceMatch::matches(xxmi::core::FuzzyResourceType::BUFFER, to_fuzzy_desc(desc), fuzzy_resolution());
}

bool FuzzyMatchResourceDesc::matches(const D3D11_TEXTURE1D_DESC *desc) const
{
	return FuzzyResourceMatch::matches(xxmi::core::FuzzyResourceType::TEXTURE1D, to_fuzzy_desc(desc), fuzzy_resolution());
}

bool FuzzyMatchResourceDesc::matches(const D3D11_TEXTURE2D_DESC *desc) const
{
	return FuzzyResourceMatch::matches(xxmi::core::FuzzyResourceType::TEXTURE2D, to_fuzzy_desc(desc), fuzzy_resolution());
}

bool FuzzyMatchResourceDesc::matches(const D3D11_TEXTURE3D_DESC *desc) const
{
	return FuzzyResourceMatch::matches(xxmi::core::FuzzyResourceType::TEXTURE3D, to_fuzzy_desc(desc), fuzzy_resolution());
}

xxmi::core::DrawCallCounts to_draw_counts(const DrawCallInfo *call_info)
{
	xxmi::core::DrawCallCounts counts;
	counts.FirstVertex = call_info->FirstVertex;
	counts.FirstIndex = call_info->FirstIndex;
	counts.FirstInstance = call_info->FirstInstance;
	counts.VertexCount = call_info->VertexCount;
	counts.IndexCount = call_info->IndexCount;
	counts.InstanceCount = call_info->InstanceCount;
	return counts;
}

bool matches_draw_info(const TextureOverride *tex_override, const DrawCallInfo *call_info)
{
	const xxmi::core::DrawCallCounts counts = call_info ? to_draw_counts(call_info) : xxmi::core::DrawCallCounts();
	return tex_override->matches_draw(call_info ? &counts : nullptr);
}

void find_texture_override_for_hash(uint32_t hash, TextureOverrideMatches *matches, DrawCallInfo *call_info)
{
	TextureOverrideMap::iterator i;
	TextureOverrideList::iterator j;

	i = lookup_textureoverride(hash);
	if (i == G->shaders_d3d11.mTextureOverrideMap.end())
		return;

	for (j = i->second.begin(); j != i->second.end(); j++) {
		if (matches_draw_info(&(*j), call_info))
			matches->push_back(&(*j));
	}
}

uint32_t get_hash_for_resource(ID3D11Resource* resource)
{
	if (!resource)
		return 0;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	const uint32_t hash = GetResourceHash(resource);
	LeaveCriticalSection(&G->locks.mCriticalSection);

	return hash;
}

// The resource kinds and descriptions Filter sections can match; the view format stands in for the resource format.
bool describe_for_filter(ID3D11Resource *resource, ID3D11ShaderResourceView *view, xxmi::core::FilterResource &out)
{
	D3D11_RESOURCE_DIMENSION dim;

	resource->GetType(&dim);

	switch (dim) {
	case D3D11_RESOURCE_DIMENSION_BUFFER: {
		D3D11_BUFFER_DESC desc;

		static_cast<ID3D11Buffer *>(resource)->GetDesc(&desc);
		out.type = xxmi::core::FuzzyResourceType::BUFFER;
		out.desc = to_fuzzy_desc(&desc);
		break;
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE1D: {
		D3D11_TEXTURE1D_DESC desc;

		static_cast<ID3D11Texture1D *>(resource)->GetDesc(&desc);
		out.type = xxmi::core::FuzzyResourceType::TEXTURE1D;
		out.desc = to_fuzzy_desc(&desc);
		break;
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE2D: {
		D3D11_TEXTURE2D_DESC desc;

		static_cast<ID3D11Texture2D *>(resource)->GetDesc(&desc);
		out.type = xxmi::core::FuzzyResourceType::TEXTURE2D;
		out.desc = to_fuzzy_desc(&desc);
		break;
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE3D: {
		D3D11_TEXTURE3D_DESC desc;

		static_cast<ID3D11Texture3D *>(resource)->GetDesc(&desc);
		out.type = xxmi::core::FuzzyResourceType::TEXTURE3D;
		out.desc = to_fuzzy_desc(&desc);
		break;
	}
	default:
		return false;
	}

	if (!view)
		return true;

	D3D11_SHADER_RESOURCE_VIEW_DESC view_desc;

	view->GetDesc(&view_desc);

	if (view_desc.Format != DXGI_FORMAT_UNKNOWN)
		out.desc.Format = view_desc.Format;

	return true;
}
