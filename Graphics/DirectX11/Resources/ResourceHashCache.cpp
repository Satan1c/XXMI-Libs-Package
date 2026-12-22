#include "Graphics/DirectX11/Resources/ResourceHash.h"
#include "Core/ResourceRegions.h"
#include "Core/Hash.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/util.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Overlay.h"
#include <DirectXTex.h>

// Creates a CPU-readable snapshot of the buffer contents and stores it in handle_info->cached_data.
// The snapshot is taken through a staging resource so the GPU buffer can be safely read by the CPU.
static bool CacheBufferData(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, ResourceHandleInfo* handle_info)
{
	// WARNING: Everything below may cause GPU/CPU sync and stall.
	// This is the slow path and should be rare.

	ID3D11DeviceContext* mOrigContext1 = context->GetPassThroughOrigContext1();

	// Query the buffer size.
	D3D11_BUFFER_DESC desc;
	buffer->GetDesc(&desc);

	// Prevent caching if it's not enabled for any of this buffer's bind flags.
	if ((desc.BindFlags & static_cast<D3D11_BIND_FLAG>(G->resources.cache_resource_data)) == 0)
		return false;

	// Acquire a cached staging buffer.
	// Buffers are pooled by size and reused across calls to avoid repeated CreateBuffer() overhead.
	ID3D11Buffer* staging = context->GetReadbackBuffer(desc.ByteWidth);

	if (!staging) {
		LogInfo("CacheBufferData: Failed to acquire staging buffer\n");
		return false;
	}

	// Allocate a CPU-owned copy.
	// The mapped staging memory becomes invalid after Unmap(),
	// so the contents must be copied before releasing it.
	void* copy = malloc(desc.ByteWidth);
	if (!copy) {
		LogInfo("CacheBufferData: Out of memory\n");
		return false;
	}

	// Copy the original GPU buffer contents into the staging buffer.
	// Copy only the valid region. Staged destination buffer can be larger than source.
	D3D11_BOX box = {};
	box.left = 0;
	box.right = desc.ByteWidth;
	box.top = 0;
	box.bottom = 1;
	box.front = 0;
	box.back = 1;

	mOrigContext1->CopySubresourceRegion(staging, 0, 0, 0, 0, buffer, 0, &box);

	// Map the staging buffer for CPU readback.
	D3D11_MAPPED_SUBRESOURCE mapped;
	HRESULT hr = context->Map(staging, 0, D3D11_MAP_READ, 0, &mapped);

	if (FAILED(hr)) {
		LogInfo("CacheBufferData: Map(D3D11_MAP_READ) failed (hr=0x%08X)\n", hr);
		free(copy);
		return false;
	}

	// Preserve the contents before unmapping the staging resource.
	memcpy(copy, mapped.pData, desc.ByteWidth);

	context->Unmap(staging, 0);

	// Store a CPU copy of the entire buffer so region hashes can be computed without re-mapping the resource multiple times.
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	handle_info->SetDataCache(copy, desc.ByteWidth);
	LeaveCriticalSection(&G->locks.mCriticalSection);

	//handle_info->cached_data_hash = crc32c_hw(0, handle_info->cached_data, handle_info->cached_data_size);
	//LogInfo("Fallback CacheBufferData size=%d, hash=%08lx, data_hash=%08lx, pResource=0x%p\n", desc.ByteWidth, handle_info->hash, handle_info->cached_data_hash, buffer);

	return true;
}

// Global "L3" cache with per-frame reset in D3D11SwapChain::Present.
// Optimized for single global "entry point" into TextureOverride's, e.g. `CheckTextureOverride = ib` from global ShaderRegEx.
// Usually, total number of handles is 5-10 times bigger than of ones bound to some specific slot.
// So lookup in dedicated continuous container is expected to be always faster than one in huge unordered map. 
xxmi::core::ResourceRegionCache<RegionHashKeyL3, RegionHashKeyHasherL3> region_hashes_global_cache(1024);

void ClearRegionHashesGlobalCache()
{
	region_hashes_global_cache.clear();
}

// Drops the cached data of every tracked resource and the L3 cache.
// The caller must hold G->locks.mCriticalSection, which is taken before mResourcesLock.
void ClearAllResourceDataCaches()
{
	EnterCriticalSectionPretty(&G->locks.mResourcesLock);

	for (auto &entry : G->resources_d3d11.mResources)
		entry.second.ClearDataCache();

	LeaveCriticalSection(&G->locks.mResourcesLock);

	ClearRegionHashesGlobalCache();
}

// Drops every L3 entry whose region overlaps [offset,
// offset + region_size) of `buffer`.
// Pass region_size == UINT_MAX to drop all entries for the buffer.
// L3 entries carry no version stamp.
// Removing the affected keys here keeps a same-frame write from being served a stale hash.
// The cache indexes its keys per resource, so other buffers are never scanned.
// The caller must hold G->locks.mCriticalSection.
void InvalidateRegionHashesForDataChange(const ID3D11Resource* buffer, const UINT offset, const UINT region_size)
{
	region_hashes_global_cache.invalidate(reinterpret_cast<uint64_t>(buffer), offset, region_size);
}

// Returns a CRC32 hash for a specific region of the buffer.
// The hash is cached per offset to avoid recomputing it for repeated draw calls.
// When `custom_resource` is supplied, it's used instead of a `buffer` as input.
uint32_t GetRegionHash(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, UINT offset, UINT size, CustomResource* custom_resource)
{
	if (!context || !buffer || !size) {
		return 0;
	}

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// Lookup offset in fast L3 cache.
	// Custom resources stay out of it:
	// a "ref" one reads a shared buffer from an offset of its own, which the key does not hold.
	// A writer's rehash frees the slot, so copy the hash out before unlocking.
	RegionHashKeyL3 level_3_cache_key{ reinterpret_cast<uint64_t>(buffer), offset, size };
	const uint32_t* h = custom_resource ? nullptr : region_hashes_global_cache.find_ptr(level_3_cache_key);
	if (h)
	{
		//LogInfo("GetRegionHash: From L3 cache: hash=%08lx, offset=%d, size=%d, pResource=0x%p, cache_size=%d \n", *h, offset, size, buffer, region_hashes_global_cache.size());
		const uint32_t cached_hash = *h;
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return cached_hash;
	}

	// Acquire HandleInfo. For dozens of thousands of handles in unordered_map, usually it's more expensive than L3 cache lookup. 
	ResourceHandleInfo* handle_info = (custom_resource == nullptr) ? GetResourceHandleInfo(buffer) : custom_resource->GetHandleInfo();
	if (!handle_info) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return 0;
	}

	uint32_t hash;

	// Lookup offset in L2 cache. This one is slower and requires `handle_info` lookup.
	RegionHashKeyL2 level_2_cache_key{ static_cast<uint64_t>(offset), size };
	hash = handle_info->GetCachedRegionHash(level_2_cache_key);
	if (hash) {
		if (!custom_resource)
			region_hashes_global_cache.insert(level_3_cache_key, hash);
		LeaveCriticalSection(&G->locks.mCriticalSection);
		//LogInfo("GetRegionHash: From L2 cache: hash=%08lx, offset=%d, size=%d, full_hash=%08lx, pResource=0x%p, cache_size=%d \n", hash, offset, size, handle_info->hash, buffer, handle_info->region_hashes_cache->GetSize());
		return hash;
	}

	// Check if cached buffer snapshot exists in RAM
	if (!handle_info->cached_data_size) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		if (custom_resource == nullptr) {
			// Stall GPU to fetch buffer data from VRAM.
			if (!CacheBufferData(context, buffer, handle_info)) {
				return 0;
			}
		} else {
			// Region hashing of custom resources is allowed only for lightweight "views" to cached pipeline data (ref or full copies).
			// Avoid stalling GPU for custom resources if data is not available.
			return 0;
		}
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	}

	// Pointer to the start of the requested region within the cached buffer cannot be outside of upper bound.
	if (offset >= handle_info->cached_data_size) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return 0;
	}

	// Upper bound of requested region must stay within the buffer size.
	UINT max_region_size = static_cast<UINT>(handle_info->cached_data_size - offset);
	if (size > max_region_size) {
		size = max_region_size;
	}

	// Make pointer for given offset in L1 cache (raw data).
	const uint8_t* ptr = handle_info->GetCachedData() + offset;

	// Compute CRC32 hash for the region.
	hash = crc32c_hw(0, ptr, size);

	// Store computed region hash in the L2 cache (local per ResourceHandleInfo).
	handle_info->CacheRegionHash(level_2_cache_key, hash);
	// Store computed region hash in the L3 cache (global per-frame).
	if (!custom_resource)
		region_hashes_global_cache.insert(level_3_cache_key, hash);

	LeaveCriticalSection(&G->locks.mCriticalSection);

	//LogInfo("GetRegionHash: New hash: frame=%d, hash=%08lx, offset=%d, size=%d, full_hash=%08lx, pResource=0x%p, cache_size=%d, data_hash=%08lx \n", G->timing.frame_no, hash, offset, size, handle_info->hash, buffer, handle_info->region_hashes_cache->GetSize(), handle_info->cached_data_hash);

	return hash;
}

// Returns the packed 4096x256x4096 cell grid coordinates corresponding to the world position.
// The packed value can be compared directly for cell equality and stored in single 32-bit container.
// When `custom_resource` is supplied, it's used instead of a `buffer` as input.
uint32_t GetSpatialHash(xxmi::d3d11::D3D11Context* context, ID3D11Buffer* buffer, const UINT offset_x, const UINT offset_y, const UINT offset_z, const float cell_size, CustomResource* custom_resource)
{
	if (!context || !buffer) {
		return 0;
	}

	// Use zero size to share the cache with region hashes, which are always non-zero.
	uint32_t size = 0;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// Acquire HandleInfo. For dozens of thousands of handles in unordered_map, usually it's more expensive than L3 cache lookup. 
	ResourceHandleInfo* handle_info = (custom_resource == nullptr) ? GetResourceHandleInfo(buffer) : custom_resource->GetHandleInfo();
	if (!handle_info) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return 0;
	}

	uint32_t hash;

	// Lookup offset in L2 cache. This one is slower and requires `handle_info` lookup.
	RegionHashKeyL2 level_2_cache_key{ (uint64_t)offset_x, size };
	hash = handle_info->GetCachedRegionHash(level_2_cache_key);
	if (hash) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		//LogInfo("GetSpatialHash: From L2 cache: hash=%08lx, full_hash=%08lx, pResource=0x%p, cache_size=%d \n", hash, handle_info->hash, buffer, handle_info->region_hashes_cache->GetSize());
		return hash;
	}

	// Check if cached buffer snapshot exists in RAM
	if (!handle_info->cached_data_size) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		if (custom_resource == nullptr) {
			// Stall GPU to fetch buffer data from VRAM.
			if (!CacheBufferData(context, buffer, handle_info)) {
				return 0;
			}
		}
		else {
			// Region hashing of custom resources is allowed only for lightweight "views" to cached pipeline data (ref or full copies).
			// Avoid stalling GPU for custom resources if data is not available.
			return 0;
		}
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	}

	// Calculate the minimal buffer size required to fit requested X Y Z offsets.
	UINT min_buffer_size = std::max({offset_x, offset_y, offset_z}) * 4 + 4;

	// Ensure upper bound does not exceed buffer size.
	if (min_buffer_size >= handle_info->cached_data_size) {
		LeaveCriticalSection(&G->locks.mCriticalSection);
		return 0;
	}

	// Make pointer for given offset in L1 cache (raw data).
	const uint8_t* ptr = handle_info->GetCachedData();

	const float* data = reinterpret_cast<const float*>(ptr);

	// Compute spatial hash for the 3D coordinates.
	hash = xxmi::core::PackCellCoords(data[offset_x], data[offset_y], data[offset_z], cell_size);

	// Store computed region hash in the L2 cache (local per ResourceHandleInfo).
	handle_info->CacheRegionHash(level_2_cache_key, hash);
	LeaveCriticalSection(&G->locks.mCriticalSection);

	//LogInfo("GetSpatialHash: New hash: frame=%d, hash=%08lx, x=%.3f, y=%.3f, z=%.3f, full_hash=%08lx, pResource=0x%p, cache_size=%d\n", G->timing.frame_no, hash, data[offset_x], data[offset_y], data[offset_z], handle_info->hash, buffer, handle_info->region_hashes_cache->GetSize());

	return hash;
}

// Returns a 64-bit difference hash (dHash) for a Texture2D resource.
// The hash is cached per resource and generation to avoid redundant GPU computations.
// Selects an appropriate mip level based on the preferred size and available texture data.
// - When `rehash_updated_mip` is enabled, the hash is recalculated using the latest updated mip.
// - When `view` is supplied, its format is used for shader resource sampling.
bool GetDhash(xxmi::d3d11::D3D11Context* context, ID3D11Resource* resource, const UINT prefer_mip_size, const bool rehash_updated_mip, uint64_t& out_hash, ID3D11View* view)
{
	out_hash = 0;

	if (!context || !resource)
		return false;

	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);

	if (dimension != D3D11_RESOURCE_DIMENSION_TEXTURE2D)
		return false;

	auto* texture = static_cast<ID3D11Texture2D*>(resource);

	D3D11_TEXTURE2D_DESC desc{};
	texture->GetDesc(&desc);

	DXGI_FORMAT format = desc.Format;

	// Prefer the format of the actual SRV (may be required for typeless resources and sRGB views).
	if (view)
	{
		D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc;
		static_cast<ID3D11ShaderResourceView*>(view)->GetDesc(&srvDesc);
		format = srvDesc.Format;
	}

	UINT mip_level = UINT_MAX;

	ResourceHandleInfo* handle_info = nullptr;

	bool has_resource_dhash = false;

	// Check the cache and select a mip while holding the global lock.
	{
		CriticalSectionGuard(&G->locks.mCriticalSection);

		handle_info = GetResourceHandleInfo(resource);

		if (handle_info)
		{
			if (handle_info->dhash_generation == handle_info->subresource_tracking.resource_generation && handle_info->dhash_generation != 0)
			{
				// Use cached dhash. Same generation means there were no data uploads to texture resource since last calculation.
				out_hash = handle_info->dhash;
				has_resource_dhash = true;
			}
			else
			{
				// By default, calculate dhash only if it wasn't calculated yet.
				bool compute_dhash = handle_info->dhash_generation == 0;
				uint64_t min_mip_generation = 0;

				// If requested, recalculate a cached dHash if new texture data was uploaded to any mip level.
				if (!compute_dhash)
				{
					compute_dhash = rehash_updated_mip;
					// Request the latest updated mip.
					if (compute_dhash)
						min_mip_generation = handle_info->subresource_tracking.resource_generation;
				}

				if (!compute_dhash)
					handle_info->dhash_generation = handle_info->subresource_tracking.resource_generation;
				else
					mip_level = handle_info->FindOptimalMip(desc, prefer_mip_size, min_mip_generation);
			}
		}
	}

	// Compute outside the global critical section.
	if (!has_resource_dhash && handle_info && mip_level != UINT_MAX)
	{
		const HRESULT hr = context->ComputeDHash(texture, mip_level, format, out_hash);

		if (FAILED(hr))
		{
			LogDebugW(L"DHash calculation failed. mip=%u, hr=0x%08X\n", mip_level, hr);

			return false;
		}

		has_resource_dhash = true;

		// Store the computed hash.
		{
			CriticalSectionGuard(&G->locks.mCriticalSection);

			handle_info = GetResourceHandleInfo(resource);

			if (handle_info)
			{
				handle_info->dhash = out_hash;
				handle_info->dhash_generation = handle_info->subresource_tracking.resource_generation;
				handle_info->dhash_mip_level = mip_level;
			}
		}
	}

	return true;
}

// Initializes CPU-side snapshot buffer.
// This buffer allows hashing without repeated GPU Map() calls.
void ResourceHandleInfo::InitializeDataCache(size_t size, size_t offset)
{
	//LogInfo("InitializeDataCache size=%d\n", size);
	spare_map_shadow.Recycle(cached_data);
	cached_data.reset();
	cached_data_offset = offset;
	cached_data_size = size;

	// Initialize region hashes cache.
	if (!region_hashes_cache)
		region_hashes_cache = std::make_unique<RegionHashesCache>();
	// Initialize region cache for this buffer size.
	region_hashes_cache->Initialize(size);
}

void ResourceHandleInfo::SetDataCache(void* src, size_t size)
{
	if (!src)
		return;

	InitializeDataCache(size);

	// Adopt memory pointer as shared_ptr, no re-allocation involved.
	cached_data = std::shared_ptr<uint8_t[]>(static_cast<uint8_t*>(src), xxmi::DataCacheDeleter{size});

	//cached_data_hash = crc32c_hw(0, GetCachedData(), size);
	//LogInfo("SetDataCache size=%d, data_hash=%08lx\n", size, cached_data_hash);
}

void ResourceHandleInfo::SetDataCacheRegion(const void* src, size_t region_size, UINT offset)
{
	if (!src || !region_size)
		return;

	// Cannot write partial region if cache not initialized.
	if (!cached_data_size) {
		LogInfo("SetDataCacheRegion Failed (not initialized): offset=%u, region_size=%zu!\n", offset, region_size);
		return;
	}

	if (offset > cached_data_size || region_size > cached_data_size - offset){
		LogInfo("SetDataCacheRegion Failed (out of bounds): offset=%u, region_size=%zu, dst_size=%zu!\n", offset, region_size, cached_data_size);
		return;
	}

	//LogInfo("SetDataCacheRegion: offset=%d, region_size=%d!\n", offset, region_size);

	// Recreate cache if it was invalidated but size is still known.
	if (!cached_data) {
		cached_data = std::shared_ptr<uint8_t[]>(new uint8_t[cached_data_size]);
		cached_data_offset = 0;
	}
		
	// Update only the affected region.
	memcpy(GetCachedData() + offset, src, region_size);

	// Invalidate only affected pages (cheap, avoids clearing the whole cache).
	if (region_hashes_cache)
		region_hashes_cache->Invalidate(offset, offset + static_cast<UINT>(region_size));

	//cached_data_hash = crc32c_hw(0, cached_data, cached_data_size);
}

uint8_t* ResourceHandleInfo::GetCachedData() {
	return cached_data.get() + cached_data_offset;
}

// Clears all cached region hashes and invalidates the CPU-side buffer snapshot.
// This forces region hashes to be recomputed the next time they are requested.
void ResourceHandleInfo::ClearDataCache()
{
	if (!cached_data_size)
		return;

	//LogInfo("ResourceHandleInfo::ClearDataCache\n");

	cached_data.reset();
	cached_data_offset = 0;
	cached_data_size = 0;

	// Drop all cached hashes and CPU snapshot.
	if (region_hashes_cache)
		region_hashes_cache->Clear();
}

void ResourceHandleInfo::CacheRegionHash(const RegionHashKeyL2& key, uint32_t hash) const
{
	if (region_hashes_cache)
		region_hashes_cache->Add(key, hash);
}

uint32_t ResourceHandleInfo::GetCachedRegionHash(const RegionHashKeyL2& key) const
{
	if (!region_hashes_cache)
		return 0;
	return region_hashes_cache->Get(key);
}

void ResourceHandleInfo::ProcessResourceCopy(const ResourceHandleInfo* srcInfo)
{
	subresource_tracking.ProcessResourceCopy(srcInfo ? &srcInfo->subresource_tracking : nullptr);
}

UINT ResourceHandleInfo::FindOptimalMip(const D3D11_TEXTURE2D_DESC& desc, UINT min_mip_size, uint64_t min_generation) const
{
	if (desc.ArraySize != 1 || desc.SampleDesc.Count != 1 || desc.MipLevels == 0)
		return UINT_MAX;

	for (UINT i = 0; i < desc.MipLevels; ++i)
	{
		// Search from smallest to largest, or largest to smallest.
		const UINT mip = min_mip_size ? desc.MipLevels - 1 - i : i;

		// Enforce minimum side length only when preferring smaller mips.
		// Mip 0 is always eligible as a fallback.
		if (min_mip_size && mip != 0)
		{
			const UINT width = (std::max)(1u, desc.Width >> mip);
			const UINT height = (std::max)(1u, desc.Height >> mip);

			if ((std::min)(width, height) < min_mip_size)
				continue;
		}

		const UINT subresource = D3D11CalcSubresource(mip, 0, desc.MipLevels);
		const uint64_t generation = GetSubresourceGeneration(subresource);

		// Skip mip without uploaded data or below required generation.
		if (!generation || (min_generation && generation < min_generation))
			continue;

		return mip;
	}

	return UINT_MAX;
}

// Helper function that clears region hash cache for a specific D3D resource.
// Used when the underlying resource contents may have changed.
void ClearResourceRegionHashCache(ID3D11Resource* resource)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);
	ResourceHandleInfo* info = GetResourceHandleInfo(resource);
	if (!info)
		return;
	info->ClearDataCache();

	// The per-resource cache is gone, but the global L3 cache is keyed by
	// (pointer, offset, size) and survives until Present.
	// Purge its entries for this resource so a stale hash cannot be served after the write.
	InvalidateRegionHashesForDataChange(resource, 0, UINT_MAX);
}
