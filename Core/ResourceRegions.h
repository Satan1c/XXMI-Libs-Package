#pragma once

#include <cstdint>
#include "Core/State/CoreState.h"
#include <algorithm>
#include <vector>
#include "Core/Containers.h"
#include <mutex>
#include <unordered_map>

// VB/IB region math moved from Graphics/DirectX11/Resources/ResourceHash.cpp
// (GetVertexBufferRegionOffset:2712, GetIndexBufferRegionOffset:2718,
// GetVertexBufferRegionSize:2727, GetIndexBufferRegionSize:2738).
// Pure math on the draw-call count fields;
// DXGI_FORMAT collapses to the single comparison the code makes
// (R32_UINT -> stride 4, else 2).


namespace xxmi {

// The DrawCallInfo fields the region math reads:
struct DrawCallRange {
	uint32_t VertexCount = 0;
	uint32_t IndexCount = 0;
	uint32_t FirstVertex = 0;
	uint32_t FirstIndex = 0;
};

uint32_t GetVertexBufferRegionOffset(uint32_t stride, const DrawCallRange &call_info, uint32_t byte_offset);
uint32_t GetIndexBufferRegionOffset(bool is_r32_uint, const DrawCallRange &call_info, uint32_t byte_offset);
uint32_t GetVertexBufferRegionSize(uint32_t stride, const DrawCallRange &call_info);
uint32_t GetIndexBufferRegionSize(bool is_r32_uint, const DrawCallRange &call_info);

}

namespace xxmi {

// The buffer types that region hashes and store read from the resource data cache.
// Collected while the command lists are parsed.
class CacheReadTypes {
public:
	void Clear() { mTypes = DataCacheBindFlags::INVALID; }

	void Note(const DataCacheBindFlags types) { mTypes |= types; }

	// The draw time consumers of region hashes only hash vertex and index buffers:
	// the TextureOverride match, the hunting overlay and frame analysis.
	// The last two can be switched on after load, so these two types are always included.
	[[nodiscard]] DataCacheBindFlags Types() const
	{
		DataCacheBindFlags types = mTypes;

		types |= DataCacheBindFlags::VERTEX_BUFFER;
		types |= DataCacheBindFlags::INDEX_BUFFER;
		return types;
	}

private:
	DataCacheBindFlags mTypes = DataCacheBindFlags::INVALID;
};

// Caching a buffer type diverts every Map of it, so region hashing only adds what the loaded INIs read.
inline DataCacheBindFlags EffectiveCacheTypes(DataCacheBindFlags user, const bool track_region_hashes, const DataCacheBindFlags read_types)
{
	if (track_region_hashes)
		user |= read_types;

	return user;
}

} // namespace xxmi

// Subresource-generation tracking moved from Graphics/DirectX11/Resources/ResourceHash.cpp.
// Pure vector/index logic; D3D11CalcSubresource is inlined as the formula
// (MipSlice + ArraySlice * MipLevels). FindOptimalMip stays in the backend
// (needs D3D11_TEXTURE2D_DESC).


namespace xxmi {

class SubresourceTracking
{
public:
	void InitializeSubresourceTracking(const uint32_t mipLevels, const uint32_t arraySize, const bool dataUploaded)
	{
		mip_levels = mipLevels;
		array_size = arraySize;

		resource_generation = 0;

		const uint32_t subresource_count = mipLevels * arraySize;

		subresource_generations.assign(subresource_count, 0);

		if (dataUploaded && subresource_count > 0) {
			// Treat initial data as one resource-generation event:
			++resource_generation;
			std::ranges::fill(subresource_generations, resource_generation);
		}
	}

	void ProcessSubresourceUpdate(const uint32_t subresource, const bool fullSubresource, const bool discard)
	{
		if (mip_levels == 0 || subresource >= subresource_generations.size())
			return;

		const bool wasInitialized = subresource_generations[subresource] != 0;

		// Every update/discard is a new generation event. Never reset:
		++resource_generation;

		// With discard, previous contents are no longer guaranteed:
		if (discard)
			std::ranges::fill(subresource_generations, 0);

		// A full upload initializes the destination subresource.
		// A partial non-discard update preserves initialization only if the subresource was already initialized:
		if (fullSubresource || (!discard && wasInitialized))
			subresource_generations[subresource] = resource_generation;
	}

	void ProcessResourceCopy(const SubresourceTracking *srcInfo)
	{
		if (mip_levels == 0)
			return;

		// A CopyResource operation is one generation event for the destination:
		++resource_generation;

		const size_t count = subresource_generations.size();

		// If the source isn't tracked, or its layout doesn't match,
		// we cannot reliably determine which destination subresources are valid:
		if (!srcInfo ||
			srcInfo->mip_levels != mip_levels ||
			srcInfo->array_size != array_size ||
			srcInfo->subresource_generations.size() != count)
		{
			std::ranges::fill(subresource_generations, 0);
		}
		else
		{
			// Copy initialization state, not generation numbers:
			for (size_t i = 0; i < count; ++i) {
				subresource_generations[i] = srcInfo->subresource_generations[i] != 0 ? resource_generation : 0;
			}
		}
	}

	void ProcessSubresourceCopy(const uint32_t dstSubresource, const bool sourceInitialized,
			const bool fullDestinationSubresource, const bool discard)
	{
		if (mip_levels == 0 || dstSubresource >= subresource_generations.size())
			return;

		const bool wasInitialized = IsSubresourceUploaded(dstSubresource);

		// One generation event per copy operation:
		++resource_generation;

		// Discard can invalidate contents outside the copied region:
		if (discard)
			std::ranges::fill(subresource_generations, 0);

		if (sourceInitialized && (fullDestinationSubresource || (!discard && wasInitialized)))
			subresource_generations[dstSubresource] = resource_generation;
		else if (!sourceInitialized)
			subresource_generations[dstSubresource] = 0;
	}

	void ProcessGenerateMips(const uint32_t mostDetailedMip, uint32_t viewMipLevels,
			const uint32_t firstArraySlice, uint32_t viewArraySize)
	{
		if (mip_levels == 0 ||
			mostDetailedMip >= mip_levels ||
			firstArraySlice >= array_size)
			return;

		// UINT_MAX means all remaining mip levels / array slices:
		const uint32_t availableMips = mip_levels - mostDetailedMip;
		const uint32_t availableSlices = array_size - firstArraySlice;

		viewMipLevels = viewMipLevels == UINT32_MAX ? availableMips : (std::min)(viewMipLevels, availableMips);

		viewArraySize = viewArraySize == UINT32_MAX ? availableSlices : (std::min)(viewArraySize, availableSlices);

		// Nothing to generate if the view contains only one mip:
		if (viewMipLevels <= 1 || viewArraySize == 0)
			return;

		// One generation event for the entire GenerateMips operation:
		++resource_generation;

		for (uint32_t slice = firstArraySlice; slice < firstArraySlice + viewArraySize; ++slice)
		{
			const uint32_t sourceSubresource = CalcSubresource(mostDetailedMip, slice, mip_levels);

			// Generated mips are only considered initialized when their source mip was already initialized:
			const bool sourceInitialized = subresource_generations[sourceSubresource] != 0;

			// The source mip itself is unchanged:
			for (uint32_t mip = mostDetailedMip + 1; mip < mostDetailedMip + viewMipLevels; ++mip)
			{
				const uint32_t subresource = CalcSubresource(mip, slice, mip_levels);
				subresource_generations[subresource] = sourceInitialized ? resource_generation : 0;
			}
		}
	}

	[[nodiscard]] bool IsSubresourceUploaded(const uint32_t subresource) const
	{
		return subresource < subresource_generations.size() && subresource_generations[subresource] != 0;
	}

	[[nodiscard]] uint32_t GetSubresourceIndex(const uint32_t mip, const uint32_t arraySlice = 0) const
	{
		// Out-of-range inputs return UINT_MAX.
		if (mip >= mip_levels || arraySlice >= array_size)
			return UINT32_MAX;

		return CalcSubresource(mip, arraySlice, mip_levels);
	}

	[[nodiscard]] uint64_t GetSubresourceGeneration(const uint32_t subresource) const
	{
		return subresource < subresource_generations.size() ? subresource_generations[subresource] : 0;
	}

	// D3D11CalcSubresource inlined: MipSlice + ArraySlice * MipLevels.
	static uint32_t CalcSubresource(const uint32_t mipSlice, const uint32_t arraySlice, const uint32_t mipLevels)
	{
		return mipSlice + arraySlice * mipLevels;
	}

	// 64-bit to match the backend fields this replaces:
	// resource_generation is compared against dhash_generation and feeds FindOptimalMip.
	// Do not narrow to 32 bits.
	uint32_t mip_levels = 0;
	uint32_t array_size = 0;
	uint64_t resource_generation = 0;
	std::vector<uint64_t> subresource_generations;
};

}

// Region-hash cache keyed by (resource, offset, size).
// Dropping one resource's entries never scans the whole table.
// Lookups stay a single FlatHashMap probe.
// Inserts, invalidations and clear() are the writers and take an internal lock,
// because they all touch keys_by_resource.
// Every access, readers included, must hold G->locks.mCriticalSection.
//
// Key needs ptr, offset and size members, and a region never has size 0.



namespace xxmi::core {

template<typename Key, typename Hasher>
class ResourceRegionCache
{
public:
	// Passed as the size to drop every entry of a resource:
	static constexpr uint32_t ALL_REGIONS = UINT32_MAX;

	explicit ResourceRegionCache(const size_t initial_capacity) :
		entries(initial_capacity)
	{}

	uint32_t *find_ptr(const Key &key)
	{
		return entries.find_ptr(key);
	}

	void insert(const Key &key, const uint32_t hash)
	{
		const std::lock_guard guard(writers);

		if (uint32_t *existing = entries.find_ptr(key)) {
			*existing = hash;
			return;
		}

		entries.insert(key, hash);
		keys_by_resource[key.ptr].push_back(key);
	}

	// Drops every entry of `ptr` overlapping [offset, offset + size):
	// a stale hash must never outlive a write to those bytes.
	void invalidate(const uint64_t ptr, const uint32_t offset, const uint32_t size)
	{
		const std::lock_guard guard(writers);

		const auto it = keys_by_resource.find(ptr);
		if (it == keys_by_resource.end())
			return;

		std::vector<Key> &keys = it->second;
		const uint64_t changed_end = static_cast<uint64_t>(offset) + size;

		const auto kept_end = std::remove_if(keys.begin(), keys.end(), [&](const Key &key) {
			// Half-open interval overlap test:
			const bool overlaps = size == ALL_REGIONS
				|| (static_cast<uint64_t>(key.offset) < changed_end && offset < static_cast<uint64_t>(key.offset) + key.size);
			if (overlaps)
				entries.erase(key);
			return overlaps;
		});
		keys.erase(kept_end, keys.end());

		if (keys.empty())
			keys_by_resource.erase(it);
	}

	void clear()
	{
		const std::lock_guard guard(writers);

		entries.clear();
		keys_by_resource.clear();
	}

private:
	std::mutex writers;
	FlatHashMap<Key, uint32_t, Hasher> entries;
	std::unordered_map<uint64_t, std::vector<Key>> keys_by_resource;
};

}
