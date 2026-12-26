#include <cassert>
#include <d3d11_4.h>

#include <algorithm>
#include <bit>
#include <numeric>

#include "Core/ResourceRegions.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Resources/CommandListWrites.h"
#include "Platform/Windows/Os/System.h"
#include "Graphics/DirectX11/State/D3D11StateTracker.h"

static UINT NextPow2(UINT v)
{
	// v <= 1 guard: std::bit_ceil(0) is UB and 1 is already a power of two.
	// (v = 0xFFFFFFFF would also be UB - the old loop wrapped to 0 there;
	// readback sizes never reach it.)
	return v <= 1 ? 1 : std::bit_ceil(v);
}

ID3D11Buffer* xxmi::d3d11::D3D11Context::GetReadbackBuffer(const UINT size)
{
	// Round the requested size up to the next power of two,
	// so buffers can be reused across similarly sized requests,
	// instead of creating a unique staging buffer for every size.
	const UINT bucket = NextPow2(size);

	// Reuse an existing staging buffer for this size bucket if available.
	ID3D11Buffer*const * existing = mReadbackBuffers.find_ptr(bucket);

	if (existing && *existing)
		return *existing;

	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = bucket;
	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	desc.MiscFlags = 0;
	desc.StructureByteStride = 0;

	ID3D11Buffer* buffer = nullptr;

	// Serialize resource creation with other device operations.
	LockResourceCreationMode();
	const HRESULT hr = mOrigDevice1->CreateBuffer(&desc, nullptr, &buffer);
	UnlockResourceCreationMode();

	if (FAILED(hr))
	{
		LogInfo("GetReadbackBuffer: CreateBuffer(size=%u bucket=%u) failed hr=%S\n", size, bucket, DescribeHresult(hr).c_str());
		return nullptr;
	}

	LogDebug("GetReadbackBuffer: Created %u-byte readback buffer\n", bucket);

	mReadbackBuffers.insert(bucket, buffer);

	return buffer;
}

HRESULT xxmi::d3d11::D3D11Context::ComputeDHash(ID3D11Texture2D* texture, const UINT mipLevel, const DXGI_FORMAT srvFormat, uint64_t& outHash)
{
	if (!mDHasher.IsInitialized())
		return E_FAIL;

	// The hasher restores the compute stage itself, but it binds on the original context, so the mirror is not told.
	const HRESULT hr = mDHasher.ComputeHash(GetPassThroughOrigContext1(), texture, mipLevel, srvFormat, outHash);
	mTracker.MarkStageUnknown(Stage::CS);

	return hr;
}

// Whether any TextureOverride that matches the resource sets this option.
// Draw match options are not checked, since a map or a copy has no draw to compare them with.
static bool AnyTextureOverrideSets(ID3D11Resource *resource, bool TextureOverride::*option)
{
	if (G->shaders_d3d11.mTextureOverrideMap.empty() && G->shaders_d3d11.mFuzzyTextureOverrides.empty())
		return false;

	CriticalSectionGuard(&G->locks.mCriticalSection);

	const TextureOverrideCandidates *candidates = get_texture_override_candidates(resource);
	if (!candidates)
		return false;

	if (candidates->hash_matches && std::ranges::any_of(*candidates->hash_matches, option))
		return true;

	return std::ranges::any_of(candidates->fuzzy_matches, option);
}

bool xxmi::d3d11::D3D11Context::MapDenyCPURead(
	ID3D11Resource *pResource,
	UINT Subresource,
	D3D11_MAP MapType,
	UINT MapFlags,
	D3D11_MAPPED_SUBRESOURCE *pMappedResource)
{
	// Currently only replacing first subresource to simplify map type,
	// and only on read access as it is unclear how to handle a read/write access.
	if (Subresource != 0)
		return false;

	return AnyTextureOverrideSets(pResource, &TextureOverride::deny_cpu_read);
}

// Check whether this buffer should have its data cached in RAM.
bool xxmi::d3d11::D3D11Context::MapTrackRegionHashes(ID3D11Resource* pResource, const D3D11_MAP MapType, const D3D11_RESOURCE_DIMENSION* dim)
{
	if (MapType == D3D11_MAP_READ || *dim != D3D11_RESOURCE_DIMENSION_BUFFER)
		return false;

	D3D11_BUFFER_DESC buf_desc;
	(static_cast<ID3D11Buffer*>(pResource))->GetDesc(&buf_desc);

	return (buf_desc.BindFlags & static_cast<D3D11_BIND_FLAG>(G->resources.cache_resource_data)) != 0;
}

void xxmi::d3d11::D3D11Context::InvalidateGpuWrites(const xxmi::GpuWriteCategory category)
{
	void *targets[xxmi::GpuWriteTargets::kMaxSlots];
	const unsigned num = mTracker.GpuWrites().Gather(category, targets);

	// The list does not own its buffers, so one may have been released since it was bound.
	// A new buffer at the same address only costs an extra readback,
	// and one the handle info map does not know is skipped by the clear.
	for (unsigned i = 0; i < num; i++)
		InvalidateBufferWrites(static_cast<ID3D11Resource *>(targets[i]));
}

void xxmi::d3d11::D3D11Context::InvalidateViewWrites(ID3D11View *view)
{
	if (!view || G->resources.cache_resource_data == DataCacheBindFlags::INVALID)
		return;

	ID3D11Resource *buffer = CachedBufferOf(view);
	if (buffer)
		InvalidateBufferWrites(buffer);
}

// Must not dereference the buffer, see InvalidateGpuWrites.
void xxmi::d3d11::D3D11Context::InvalidateBufferWrites(ID3D11Resource *buffer)
{
	if (mDeferred)
		mRecordedWrites.Add(buffer);

	ClearResourceRegionHashCache(buffer);
}

void xxmi::d3d11::D3D11Context::InvalidateResourceWrites(ID3D11Resource *resource)
{
	if (G->resources.cache_resource_data == DataCacheBindFlags::INVALID)
		return;

	RecordDeferredWrite(resource);
	ClearResourceRegionHashCache(resource);
}

// The recorded write reaches the buffer only when the command list is executed,
// and by then the cached data may have been read back or replaced on another context.
void xxmi::d3d11::D3D11Context::RecordDeferredWrite(ID3D11Resource *resource, const uint64_t data_version)
{
	if (!mDeferred || G->resources.cache_resource_data == DataCacheBindFlags::INVALID)
		return;

	if (resource && CachedBufferOf(resource))
		mRecordedWrites.Add(resource, data_version);
}

// Call for every finished recording, also one that gave no command list, so its writes do not reach the next one.
void xxmi::d3d11::D3D11Context::AttachRecordedWrites(ID3D11CommandList *command_list)
{
	if (mRecordedWrites.Empty())
		return;

	if (command_list) {
		const HRESULT hr = CommandListWrites::Attach(command_list, mRecordedWrites);
		if (FAILED(hr))
			LogInfo("Cannot attach the buffer writes to command list %p, cached data may be stale: 0x%x\n", command_list, hr);
	}

	mRecordedWrites.Clear();
}

// Call each time the command list is executed: every run writes its buffers again.
void xxmi::d3d11::D3D11Context::InvalidateCommandListWrites(ID3D11CommandList *command_list)
{
	if (!command_list || G->resources.cache_resource_data == DataCacheBindFlags::INVALID)
		return;

	const Microsoft::WRL::ComPtr<CommandListWrites> attached = CommandListWrites::Of(command_list);
	if (!attached)
		return;

	for (const xxmi::BufferWrite &write : attached->writes) {
		// A command list executed on a deferred context becomes part of the one recorded there:
		if (mDeferred)
			mRecordedWrites.Add(write.buffer, write.data_version);

		ClearSupersededDataCache(static_cast<ID3D11Resource *>(write.buffer), write.data_version);
	}
}

// Takes the resource's spare buffer if it is big enough.
// The lock matches UpdateResourceDataCacheFromMap, which publishes the snapshot.
static void* TakeSpareMapShadow(ID3D11Resource *pResource, const size_t size)
{
	void *spare = nullptr;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	ResourceHandleInfo *info = GetResourceHandleInfo(pResource);
	if (info)
		spare = info->spare_map_shadow.Take(size);

	LeaveCriticalSection(&G->locks.mCriticalSection);

	return spare;
}

// Keeps a shadow buffer that was not adopted as the snapshot instead of freeing it.
static void RecycleMapShadow(ID3D11Resource *pResource, void *shadow, const size_t size)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	ResourceHandleInfo *info = GetResourceHandleInfo(pResource);
	if (info)
		info->spare_map_shadow.Give(static_cast<uint8_t*>(shadow), size);
	else
		free(shadow);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Context::TrackAndDivertMap(const HRESULT map_hr, ID3D11Resource *pResource,
		UINT Subresource, D3D11_MAP MapType, UINT MapFlags,
		D3D11_MAPPED_SUBRESOURCE *pMappedResource)
{
	D3D11_RESOURCE_DIMENSION dim;
	ID3D11Buffer *buf = nullptr;
	ID3D11Texture1D *tex1d = nullptr;
	ID3D11Texture2D *tex2d = nullptr;
	ID3D11Texture3D *tex3d = nullptr;
	D3D11_BUFFER_DESC buf_desc;
	D3D11_TEXTURE1D_DESC tex1d_desc;
	D3D11_TEXTURE2D_DESC tex2d_desc;
	D3D11_TEXTURE3D_DESC tex3d_desc;
	MappedResourceInfo *map_info = nullptr;
	void *replace = nullptr;
	bool divertable = false, divert = false, track = false;
	bool write = false, read = false, deny = false;
	bool track_texture_state = false;
	Profiling::State profiling_state;
	Profiling::Overhead *profiling_path = nullptr;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	if (FAILED(map_hr) || !pResource || !pMappedResource || !pMappedResource->pData) {
		profiling_path = &Profiling::map_early_out_overhead;
		goto out_profile;
	}

	switch (MapType) {
		case D3D11_MAP_READ_WRITE:
			read = true;
			// Fall through
		case D3D11_MAP_WRITE_DISCARD:
			divertable = true;
			// Fall through
		case D3D11_MAP_WRITE:
		case D3D11_MAP_WRITE_NO_OVERWRITE:
			write = true;
			// We can't divert these last two since we have no way to know which addresses the application wrote to,
			// and trying anyway crashes FC4. We still need the hash tracking code to run on these though
			// (necessary for FC4), so we still go ahead and track the mapping.
			// We might actually be able to get rid of diverting altogether for all these and only use tracking - seems like it might be safe to read from all these IO mapped addresses,
			// but not sure about performance or if there might be any unintended consequences like uninitialised data:
			{
				const Profiling::ScopedTimer timer(&Profiling::map_track_hash_overhead);
				divert = track = MapTrackResourceHashUpdate(pResource, Subresource);
			}
			break;

		case D3D11_MAP_READ:
			read = divertable = true;
			{
				const Profiling::ScopedTimer timer(&Profiling::map_deny_read_overhead);
				divert = deny = MapDenyCPURead(pResource, Subresource, MapType, MapFlags, pMappedResource);
			}
			break;
	}

	pResource->GetType(&dim);

	// Track Texture2D subresource uploads (mips).
	// Out of range subresources are rejected later by ProcessSubresourceUpdate,
	// so the desc is not needed here.
	if (dim == D3D11_RESOURCE_DIMENSION_TEXTURE2D && write)
		track_texture_state = true;

	// Divert CB or IB or VB buffer for use in region hashes system cache.
	// Data will be copied during TrackAndDivertUnmap from allocated replacement.
	if (!divert && G->resources.cache_resource_data != DataCacheBindFlags::INVALID) {
		const Profiling::ScopedTimer timer(&Profiling::map_region_hashes_overhead);
		divert = MapTrackRegionHashes(pResource, MapType, &dim);
	}

	if (!track && !divert && !track_texture_state) {
		profiling_path = &Profiling::map_early_out_overhead;
		goto out_profile;
	}

	map_info = &mMappedResources[pResource][Subresource];

	map_info->mapped_writable = write;
	map_info->subresource = Subresource;
	map_info->map_type = MapType;
	map_info->tracks_texture_subresource = track_texture_state;

	memcpy(&map_info->map, pMappedResource, sizeof(D3D11_MAPPED_SUBRESOURCE));

	if (!divertable || !divert)
		goto out_profile;

	switch (dim) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			buf = static_cast<ID3D11Buffer*>(pResource);
			buf->GetDesc(&buf_desc);
			map_info->size = buf_desc.ByteWidth;
			map_info->bind_flags = buf_desc.BindFlags;
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			tex1d = static_cast<ID3D11Texture1D*>(pResource);
			tex1d->GetDesc(&tex1d_desc);
			map_info->size = dxgi_format_size(tex1d_desc.Format) * tex1d_desc.Width;
			map_info->bind_flags = tex1d_desc.BindFlags;
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			tex2d = static_cast<ID3D11Texture2D*>(pResource);
			tex2d->GetDesc(&tex2d_desc);
			map_info->size = pMappedResource->RowPitch * tex2d_desc.Height;
			map_info->bind_flags = tex2d_desc.BindFlags;
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			tex3d = static_cast<ID3D11Texture3D*>(pResource);
			tex3d->GetDesc(&tex3d_desc);
			map_info->size = pMappedResource->DepthPitch * tex3d_desc.Depth;
			map_info->bind_flags = tex3d_desc.BindFlags;
			break;
		default:
			goto out_profile;
	}

	{
		const Profiling::ScopedTimer timer(&Profiling::map_divert_copy_overhead);

		replace = TakeSpareMapShadow(pResource, map_info->size);
		if (!replace)
			replace = malloc(map_info->size);
		if (!replace) {
			LogInfo("TrackAndDivertMap out of memory\n");
			goto out_profile;
		}

		if (read && !deny)
			memcpy(replace, pMappedResource->pData, map_info->size);
		else if (deny)
			memset(replace, 0, map_info->size);
	}

	map_info->orig_pData = pMappedResource->pData;
	map_info->map.pData = replace;
	pMappedResource->pData = replace;

out_profile:
	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::map_overhead, profiling_path);
}

// Returns the version of the cached data that now holds the write, or 0 if none does.
uint64_t UpdateResourceDataCacheFromMap(ID3D11Resource* pResource, void* data, size_t size, bool* deallocate_diverted_memory)
{
	if (!data || !size)
		return 0;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	ResourceHandleInfo* info = GetResourceHandleInfo(pResource);

	if (!info) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return 0;
	}

	//LogInfo("UpdateResourceDataCacheFromMap size=%d, pResource=%p\n", size, pResource);
	info->SetDataCache(data, size);

	// The snapshot now describes different bytes,
	// so any L3 entry computed from the previous contents of this buffer is stale.
	// SetDataCache rebuilt the L2 cache, but L3 is per (pointer, offset,
	// size) and survives until Present.
	InvalidateRegionHashesForDataChange(pResource, 0, static_cast<UINT>(size));

	if (deallocate_diverted_memory)
		*deallocate_diverted_memory = false;

	const uint64_t data_version = info->data_version;

	LeaveCriticalSection(&G->locks.mCriticalSection);

	//LogInfo("Unmap CacheBufferData size=%d, hash=%08lx, data_hash=%08lx, pResource=0x%p\n", size, info->hash, info->cached_data_hash, pResource);
	return data_version;
}

static bool IsBufferResource(ID3D11Resource* resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);

	return dimension == D3D11_RESOURCE_DIMENSION_BUFFER;
}

// Only the private copy of a diverted write can become the snapshot:
// without one map.pData is driver memory, which is gone after Unmap.
// The other writable maps change the buffer unseen:
// they drop the snapshot and leave the next readers to fetch only what they need.
// Returns the version of the cached data that now holds the write, or 0 if none does.
static uint64_t UpdateResourceDataCacheAfterWrite(ID3D11Resource* pResource, const MappedResourceInfo& map_info,
		bool* deallocate_diverted_memory)
{
	// Only buffer snapshots are ever read back, so a texture write needs neither the lock nor a copy.
	if (G->resources.cache_resource_data == DataCacheBindFlags::INVALID || !IsBufferResource(pResource))
		return 0;

	if (!map_info.orig_pData) {
		MarkResourceWrittenUnseen(pResource);
		return 0;
	}

	if ((map_info.bind_flags & static_cast<D3D11_BIND_FLAG>(G->resources.cache_resource_data)) != 0) {
		const Profiling::ScopedTimer timer(&Profiling::unmap_data_cache_overhead);
		return UpdateResourceDataCacheFromMap(pResource, map_info.map.pData, map_info.size, deallocate_diverted_memory);
	}

	return 0;
}

void xxmi::d3d11::D3D11Context::TrackAndDivertUnmap(ID3D11Resource *pResource, const UINT Subresource)
{
	Profiling::State profiling_state;
	Profiling::Overhead *profiling_path = &Profiling::unmap_early_out_overhead;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	const auto resource_it = mMappedResources.find(pResource);

	if (resource_it != mMappedResources.end())
	{
		const auto subresource_it = resource_it->second.find(Subresource);

		if (subresource_it != resource_it->second.end())
		{
			const MappedResourceInfo* map_info = &subresource_it->second;
			profiling_path = nullptr;

			bool deallocate_diverted_memory = true;

			if (map_info->mapped_writable) {
				const uint64_t data_version = UpdateResourceDataCacheAfterWrite(pResource, *map_info, &deallocate_diverted_memory);
				RecordDeferredWrite(pResource, data_version);
			}

			if (G->resources.track_texture_updates == 1 && Subresource == 0 && map_info->mapped_writable) {
				const Profiling::ScopedTimer timer(&Profiling::unmap_rehash_overhead);
				UpdateResourceHashFromCPU(pResource, map_info->map.pData, map_info->map.RowPitch, map_info->map.DepthPitch);
			}

			if (map_info->orig_pData) {
				const Profiling::ScopedTimer timer(&Profiling::unmap_copy_back_overhead);

				if (map_info->mapped_writable)
					memcpy(map_info->orig_pData, map_info->map.pData, map_info->size);

				if (deallocate_diverted_memory) {
					RecycleMapShadow(pResource, map_info->map.pData, map_info->size);
				}
			}

			// A writable mapping has now completed.
			// Treat it as an upload to this subresource.
			if (map_info->tracks_texture_subresource && map_info->mapped_writable)
			{
				const Profiling::ScopedTimer timer(&Profiling::unmap_texture_state_overhead);

				const bool discard = map_info->map_type == D3D11_MAP_WRITE_DISCARD;

				// Map doesn't tell us which pixels/bytes were written.
				const bool full_subresource = true;

				UpdateTextureSubresourceState(pResource, map_info->subresource, full_subresource, discard);
			}

			// Remove only this mapped subresource.
			resource_it->second.erase(subresource_it);

			if (resource_it->second.empty())
				mMappedResources.erase(resource_it);
		}
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::map_overhead, profiling_path);
}

STDMETHODIMP xxmi::d3d11::D3D11Context::Map(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pResource,
	/* [annotation] */
	__in  UINT Subresource,
	/* [annotation] */
	__in  D3D11_MAP MapType,
	/* [annotation] */
	__in  UINT MapFlags,
	/* [annotation] */
	__out D3D11_MAPPED_SUBRESOURCE *pMappedResource)
{
	HRESULT hr;

	hr = _orig->Map(pResource, Subresource, MapType, MapFlags, pMappedResource);

	TrackAndDivertMap(hr, pResource, Subresource, MapType, MapFlags, pMappedResource);

	return hr;
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::Unmap(THIS_
	/* [annotation] */
	__in ID3D11Resource *pResource,
	/* [annotation] */
	__in  UINT Subresource)
{
	TrackAndDivertUnmap(pResource, Subresource);
	_orig->Unmap(pResource, Subresource);
}

static void LogRegionCopy(ID3D11Texture2D *srcTex, ID3D11Texture2D *dstTex,
		const UINT DstX, const UINT DstY, const D3D11_BOX *pSrcBox)
{
	D3D11_TEXTURE2D_DESC srcDesc, dstDesc;
	uint32_t srcHash, dstHash;

	srcTex->GetDesc(&srcDesc);
	dstTex->GetDesc(&dstDesc);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		srcHash = GetResourceHash(srcTex);
		dstHash = GetResourceHash(dstTex);
	LeaveCriticalSection(&G->locks.mCriticalSection);

	LogDebug("CopySubresourceRegion %08lx (%u:%u x %u:%u / %u x %u) -> %08lx (%u x %u / %u x %u)\n",
			srcHash, pSrcBox->left, pSrcBox->right, pSrcBox->top, pSrcBox->bottom, srcDesc.Width, srcDesc.Height,
			dstHash, DstX, DstY, dstDesc.Width, dstDesc.Height);
}

/*
 * Used for CryEngine games like Lichdom that copy a 2D rectangle from the
 * colour render target to a texture as an input for transparent refraction
 * effects. Expands the rectange to the full width.
 */
bool xxmi::d3d11::D3D11Context::ExpandRegionCopy(ID3D11Resource *pDstResource, const UINT DstX,
		UINT DstY, ID3D11Resource *pSrcResource, const D3D11_BOX *pSrcBox,
		UINT *replaceDstX, D3D11_BOX *replaceBox)
{
	ID3D11Texture2D *srcTex = static_cast<ID3D11Texture2D*>(pSrcResource);
	ID3D11Texture2D *dstTex = static_cast<ID3D11Texture2D*>(pDstResource);
	D3D11_TEXTURE2D_DESC dstDesc;
	D3D11_RESOURCE_DIMENSION srcDim, dstDim;

	if (!pSrcResource || !pDstResource || !pSrcBox)
		return false;

	pSrcResource->GetType(&srcDim);
	pDstResource->GetType(&dstDim);
	if (srcDim != dstDim || srcDim != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		return false;

	if (gLogVerbosity >= LogVerbosity::DEBUG)
		LogRegionCopy(srcTex, dstTex, DstX, DstY, pSrcBox);

	if (!AnyTextureOverrideSets(dstTex, &TextureOverride::expand_region_copy))
		return false;

	dstTex->GetDesc(&dstDesc);

	memcpy(replaceBox, pSrcBox, sizeof(D3D11_BOX));
	*replaceDstX = 0;
	replaceBox->left = 0;
	replaceBox->right = dstDesc.Width;

	return true;
}

// Replicate current region copy on cached data for region hash tracking system.
// Useful when game constructs semi-static buffer out of multiple resources that are set via Map().
void CopySubresourceRegionCache(ID3D11Resource* pSrcResource, ID3D11Resource* pDstResource, UINT DstX, const D3D11_BOX* pSrcBox)
{
	D3D11_RESOURCE_DIMENSION dim;
	pDstResource->GetType(&dim);
	if (dim != D3D11_RESOURCE_DIMENSION_BUFFER)
		return;

	D3D11_BUFFER_DESC dst_desc;
	(static_cast<ID3D11Buffer*>(pDstResource))->GetDesc(&dst_desc);

	// Cache the destination buffer only if at least one of its bind flags is selected for resource data caching.
	if ((dst_desc.BindFlags & static_cast<D3D11_BIND_FLAG>(G->resources.cache_resource_data)) == 0)
		return;

	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		ResourceHandleInfo* src_info = GetResourceHandleInfo(pSrcResource);
		ResourceHandleInfo* dst_info = GetResourceHandleInfo(pDstResource);

		if (!dst_info) {
			return;
		}

		// A source without handle info has no cached data either, so its size of 0 drops the target's.
		xxmi::CacheCopyRange range;
		const xxmi::CacheCopyResult result = xxmi::resolve_cache_copy_range(pSrcBox != nullptr, pSrcBox ? pSrcBox->left : 0,
				pSrcBox ? pSrcBox->right : 0, src_info && src_info->cached_data ? src_info->cached_data_size : 0, &range);

		if (result == xxmi::CacheCopyResult::NOTHING)
			return;

		if (result == xxmi::CacheCopyResult::UNCACHED) {
			// Copy is happening from uncached data -> reset dst cache and leave it to slow fallback path.
			dst_info->ClearDataCache();
			// The dst contents changed but the copy range is unknown,
			// so every L3 entry for the dst buffer may be stale.
			InvalidateRegionHashesForDataChange(pDstResource, 0, UINT_MAX);
			return;
		}

		// Without a snapshot of the destination, the other bytes of a new one would be uninitialised.
		// The first read fills it from the GPU instead:
		if (!dst_info->cached_data) {
			// Region hashes read back on their own exist without a snapshot, and are stale after any copy:
			ClearResourceRegionHashCache(pDstResource);

			if (!xxmi::copy_covers_buffer(DstX, range.size, dst_desc.ByteWidth))
				return;
		}

		// Initialize new cache of dst size.
		if (!dst_info->cached_data_size)
			dst_info->InitializeDataCache(dst_desc.ByteWidth);

		dst_info->SetDataCacheRegion(src_info->GetCachedData() + range.offset, range.size, DstX);

		// The dst snapshot just changed in [DstX, DstX + range.size).
		InvalidateRegionHashesForDataChange(pDstResource, DstX, static_cast<UINT>(range.size));

	}

}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CopySubresourceRegion(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pDstResource,
	/* [annotation] */
	__in  UINT DstSubresource,
	/* [annotation] */
	__in  UINT DstX,
	/* [annotation] */
	__in  UINT DstY,
	/* [annotation] */
	__in  UINT DstZ,
	/* [annotation] */
	__in  ID3D11Resource *pSrcResource,
	/* [annotation] */
	__in  UINT SrcSubresource,
	/* [annotation] */
	__in_opt  const D3D11_BOX *pSrcBox)
{
	D3D11_BOX replaceSrcBox;
	UINT replaceDstX = DstX;

	if (G->hunting.hunting && G->resources.track_texture_updates != 2) { // Any hunting mode - want to catch hash contamination even while soft disabled
		MarkResourceHashContaminated(pDstResource, DstSubresource, pSrcResource, SrcSubresource, 'S', DstX, DstY, DstZ, pSrcBox);
	}

	if (ExpandRegionCopy(pDstResource, DstX, DstY, pSrcResource, pSrcBox, &replaceDstX, &replaceSrcBox))
		pSrcBox = &replaceSrcBox;

	 _orig->CopySubresourceRegion(pDstResource, DstSubresource, replaceDstX, DstY, DstZ,
		pSrcResource, SrcSubresource, pSrcBox);

	 // Track actual destination subresource modifications.
	 UpdateTextureSubresourceStateFromCopy(pDstResource, DstSubresource, replaceDstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox);

	// We only update the destination resource hash when the entire subresource 0 is updated and pSrcBox is nullptr.
	// We could check if the pSrcBox fills the entire resource,
	// but if the game is using pSrcBox it stands to reason that it won't always fill the entire resource,
	// and the hashes might be less predictable.
	// Possibly something to enable as an option in the future if there is a proven need.
	if (G->resources.track_texture_updates == 1 && DstSubresource == 0 && DstX == 0 && DstY == 0 && DstZ == 0 && pSrcBox == nullptr)
		PropagateResourceHash(pDstResource, pSrcResource);

	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID) {
		CopySubresourceRegionCache(pSrcResource, pDstResource, DstX, pSrcBox);

		// The source may change before the copy runs, so no cached data is sure to match it:
		RecordDeferredWrite(pDstResource);
	}
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::CopyResource(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pDstResource,
	/* [annotation] */
	__in  ID3D11Resource *pSrcResource)
{
	if (G->hunting.hunting && G->resources.track_texture_updates != 2) { // Any hunting mode - want to catch hash contamination even while soft disabled
		MarkResourceHashContaminated(pDstResource, 0, pSrcResource, 0, 'C', 0, 0, 0, nullptr);
	}

	InvalidateResourceWrites(pDstResource);

	TextureOverrideMatches matches;
	find_texture_overrides_for_resource(pDstResource, &matches, nullptr);

	if (!matches.empty()) {
		// Use CopySubresourceRegion when copying to resized buffer
		//
		// Otherwise CopyResource fails on buffers size mismatch

		const TextureOverride* textureOverride = nullptr;
		int override_byte_width = -1;

		for (unsigned i = 0; i < matches.size(); i++) {
			textureOverride = matches[i];
			if (textureOverride->override_byte_width > override_byte_width) {
				override_byte_width = textureOverride->override_byte_width;
			}
		}

		if (override_byte_width != -1) {
			_orig->CopySubresourceRegion(
				pDstResource,           // pDstResource
				0,                      // DstSubresource (0 for buffers)
				0,                      // DstX (byte offset into destination buffer)
				0, 0,                   // DstY, DstZ (must be 0 for buffer)
				pSrcResource,           // pSrcResource
				0,                      // SrcSubresource (0 for buffers)
				nullptr                    // pSrcBox (can be nullptr to copy whole buffer)
			);

			if (G->resources.track_texture_updates == 1)
				PropagateResourceHash(pDstResource, pSrcResource);

			return;
		}
	}

	_orig->CopyResource(pDstResource, pSrcResource);

	// Propagate subresource initialization state.
	UpdateTextureResourceStateFromCopy(pDstResource, pSrcResource);

	if (G->resources.track_texture_updates == 1)
		PropagateResourceHash(pDstResource, pSrcResource);
}

static bool IsEmptyDstBox(const D3D11_BOX* box)
{
	return box && (box->left >= box->right || box->top >= box->bottom || box->front >= box->back);
}

template <typename Write>
static void write_tracked_subresource(ID3D11Resource *pDstResource, const UINT DstSubresource, const D3D11_BOX *pDstBox,
		const void *pSrcData, const UINT SrcRowPitch, const UINT SrcDepthPitch, const Write &write)
{
	if (G->hunting.hunting && G->resources.track_texture_updates != 2) { // Any hunting mode - want to catch hash contamination even while soft disabled
		MarkResourceHashContaminated(pDstResource, DstSubresource, nullptr, 0, 'U', 0, 0, 0, nullptr);
	}

	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID)
		ClearResourceRegionHashCache(pDstResource);

	write();

	 // Handle full subresource upload.
	 if (pSrcData && !IsEmptyDstBox(pDstBox))
		 UpdateTextureSubresourceState(pDstResource, DstSubresource, pDstBox == nullptr, false);

	// We only update the destination resource hash when the entire subresource 0 is updated and pDstBox is nullptr.
	// We could check if the pDstBox fills the entire resource,
	// but if the game is using pDstBox it stands to reason that it won't always fill the entire resource,
	// and the hashes might be less predictable.
	// Possibly something to enable as an option in the future if there is a proven need.
	if (G->resources.track_texture_updates == 1 && DstSubresource == 0 && pDstBox == nullptr)
		UpdateResourceHashFromCPU(pDstResource, pSrcData, SrcRowPitch, SrcDepthPitch);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::UpdateSubresource(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pDstResource,
	/* [annotation] */
	__in  UINT DstSubresource,
	/* [annotation] */
	__in_opt  const D3D11_BOX *pDstBox,
	/* [annotation] */
	__in  const void *pSrcData,
	/* [annotation] */
	__in  UINT SrcRowPitch,
	/* [annotation] */
	__in  UINT SrcDepthPitch)
{
	RecordDeferredWrite(pDstResource);

	write_tracked_subresource(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch, [&] {
		_orig->UpdateSubresource(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch);
	});
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::WriteToSubresource(ID3D11Resource *pDstResource, const UINT DstSubresource, const D3D11_BOX *pDstBox, const void *pSrcData, const UINT SrcRowPitch, const UINT SrcDepthPitch)
{
	assert(_interface_version >= 3);

	write_tracked_subresource(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch, [&] {
		static_cast<ID3D11Device3*>(_orig)->WriteToSubresource(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch);
	});
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::GenerateMips(THIS_
	/* [annotation] */
	__in  ID3D11ShaderResourceView *pShaderResourceView)
{
	 _orig->GenerateMips(pShaderResourceView);
	 UpdateTextureGenerateMipsState(pShaderResourceView);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ResolveSubresource(THIS_
	/* [annotation] */
	__in  ID3D11Resource *pDstResource,
	/* [annotation] */
	__in  UINT DstSubresource,
	/* [annotation] */
	__in  ID3D11Resource *pSrcResource,
	/* [annotation] */
	__in  UINT SrcSubresource,
	/* [annotation] */
	__in  DXGI_FORMAT Format)
{
	 _orig->ResolveSubresource(pDstResource, DstSubresource, pSrcResource, SrcSubresource,
		Format);

	 UpdateTextureSubresourceStateFromResolve(pDstResource, DstSubresource, pSrcResource, SrcSubresource);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::CopySubresourceRegion1(
	/* [annotation] */
	_In_  ID3D11Resource *pDstResource,
	/* [annotation] */
	_In_  UINT DstSubresource,
	/* [annotation] */
	_In_  UINT DstX,
	/* [annotation] */
	_In_  UINT DstY,
	/* [annotation] */
	_In_  UINT DstZ,
	/* [annotation] */
	_In_  ID3D11Resource *pSrcResource,
	/* [annotation] */
	_In_  UINT SrcSubresource,
	/* [annotation] */
	_In_opt_  const D3D11_BOX *pSrcBox,
	/* [annotation] */
	_In_  UINT CopyFlags)
{
	InvalidateResourceWrites(pDstResource);

	_orig->CopySubresourceRegion1(pDstResource, DstSubresource, DstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox, CopyFlags);

	UpdateTextureSubresourceStateFromCopy(pDstResource, DstSubresource, DstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox, CopyFlags);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::UpdateSubresource1(
	/* [annotation] */
	_In_  ID3D11Resource *pDstResource,
	/* [annotation] */
	_In_  UINT DstSubresource,
	/* [annotation] */
	_In_opt_  const D3D11_BOX *pDstBox,
	/* [annotation] */
	_In_  const void *pSrcData,
	/* [annotation] */
	_In_  UINT SrcRowPitch,
	/* [annotation] */
	_In_  UINT SrcDepthPitch,
	/* [annotation] */
	_In_  UINT CopyFlags)
{
	InvalidateResourceWrites(pDstResource);

	_orig->UpdateSubresource1(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch, CopyFlags);

	// TODO: Track resource hash updates

	if (pSrcData && !IsEmptyDstBox(pDstBox))
	{
		const bool discard = (CopyFlags & D3D11_COPY_DISCARD) != 0;
		UpdateTextureSubresourceState(pDstResource, DstSubresource, pDstBox == nullptr, discard);
	}
}


void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::DiscardResource(
	/* [annotation] */
	_In_  ID3D11Resource *pResource)
{
	InvalidateResourceWrites(pResource);

	_orig->DiscardResource(pResource);
}

// A tile region can span several subresources and need not fill any of them:
// every subresource of the texture counts as partly written.
static void MarkTextureTilesWritten(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);

	if (dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		return;

	D3D11_TEXTURE2D_DESC desc;
	static_cast<ID3D11Texture2D*>(resource)->GetDesc(&desc);

	for (UINT subresource = 0; subresource < desc.MipLevels * desc.ArraySize; ++subresource)
		UpdateTextureSubresourceState(resource, subresource, false, false);
}

// For writes and for remapped tiles, which change the contents without a write.
void xxmi::d3d11::D3D11Context::TrackTileWrite(ID3D11Resource *resource)
{
	if (!resource)
		return;

	InvalidateResourceWrites(resource);
	MarkTextureTilesWritten(resource);
}

static void MarkTilesContaminated(ID3D11Resource *dest, const D3D11_TILED_RESOURCE_COORDINATE *start,
		ID3D11Resource *src, const char type)
{
	if (!start || !G->hunting.hunting || G->resources.track_texture_updates == 2)
		return;

	MarkResourceHashContaminated(dest, start->Subresource, src, 0, type, 0, 0, 0, nullptr);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::UpdateTileMappings(ID3D11Resource *pTiledResource, const UINT NumTiledResourceRegions, const D3D11_TILED_RESOURCE_COORDINATE *pTiledResourceRegionStartCoordinates, const D3D11_TILE_REGION_SIZE *pTiledResourceRegionSizes, ID3D11Buffer *pTilePool, const UINT NumRanges, const UINT *pRangeFlags, const UINT *pTilePoolStartOffsets, const UINT *pRangeTileCounts, const UINT Flags)
{
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<ID3D11DeviceContext2*>(_orig)->UpdateTileMappings(pTiledResource, NumTiledResourceRegions,
		pTiledResourceRegionStartCoordinates, pTiledResourceRegionSizes, pTilePool, NumRanges, pRangeFlags,
		pTilePoolStartOffsets, pRangeTileCounts, Flags);

	TrackTileWrite(pTiledResource);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::CopyTileMappings(ID3D11Resource *pDestTiledResource, const D3D11_TILED_RESOURCE_COORDINATE *pDestRegionStartCoordinate, ID3D11Resource *pSourceTiledResource, const D3D11_TILED_RESOURCE_COORDINATE *pSourceRegionStartCoordinate, const D3D11_TILE_REGION_SIZE *pTileRegionSize, const UINT Flags)
{
	assert(_interface_version >= 2);
	const HRESULT hr = static_cast<ID3D11DeviceContext2*>(_orig)->CopyTileMappings(pDestTiledResource, pDestRegionStartCoordinate,
		pSourceTiledResource, pSourceRegionStartCoordinate, pTileRegionSize, Flags);

	TrackTileWrite(pDestTiledResource);

	return hr;
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::CopyTiles(ID3D11Resource *pTiledResource, const D3D11_TILED_RESOURCE_COORDINATE *pTileRegionStartCoordinate, const D3D11_TILE_REGION_SIZE *pTileRegionSize, ID3D11Buffer *pBuffer, const UINT64 BufferStartOffsetInBytes, const UINT Flags)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->CopyTiles(pTiledResource, pTileRegionStartCoordinate, pTileRegionSize,
		pBuffer, BufferStartOffsetInBytes, Flags);

	if (Flags & D3D11_TILE_COPY_SWIZZLED_TILED_RESOURCE_TO_LINEAR_BUFFER)
	{
		TrackTileWrite(pBuffer);
		return;
	}

	MarkTilesContaminated(pTiledResource, pTileRegionStartCoordinate, pBuffer, 'S');
	TrackTileWrite(pTiledResource);
}

void STDMETHODCALLTYPE xxmi::d3d11::D3D11Context::UpdateTiles(ID3D11Resource *pDestTiledResource, const D3D11_TILED_RESOURCE_COORDINATE *pDestTileRegionStartCoordinate, const D3D11_TILE_REGION_SIZE *pDestTileRegionSize, const void *pSourceTileData, const UINT Flags)
{
	assert(_interface_version >= 2);
	static_cast<ID3D11DeviceContext2*>(_orig)->UpdateTiles(pDestTiledResource, pDestTileRegionStartCoordinate, pDestTileRegionSize,
		pSourceTileData, Flags);

	MarkTilesContaminated(pDestTiledResource, pDestTileRegionStartCoordinate, nullptr, 'U');
	TrackTileWrite(pDestTiledResource);
}
