#pragma once

#include <cstdint>
#include <cstddef>
#include "Core/State/CoreState.h"
#include <algorithm>
#include <bit>
#include <vector>
#include <cstring>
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

struct CacheCopyRange {
	size_t offset = 0;
	size_t size = 0;
};

enum class CacheCopyResult {
	COPY,
	NOTHING,
	UNCACHED,
};

// The element count of a view into a buffer an override resized to buffer_elements elements.
// The view keeps its first element and is never made smaller; a buffer_elements of -1 is no override.
inline uint32_t resized_view_elements(const int buffer_elements, const uint32_t first_element, const uint32_t view_elements)
{
	if (buffer_elements < 0 || static_cast<uint32_t>(buffer_elements) <= first_element)
		return view_elements;

	return (std::max)(view_elements, static_cast<uint32_t>(buffer_elements) - first_element);
}

// The bytes of a cached source buffer that a CopySubresourceRegion box covers.
// A missing box covers the whole source; an empty box covers nothing,
// so it must not fall back to "whole source from the box offset".
inline CacheCopyResult resolve_cache_copy_range(const bool has_box, const uint32_t left, const uint32_t right,
		const size_t source_size, CacheCopyRange *range)
{
	if (!source_size)
		return CacheCopyResult::UNCACHED;

	if (!has_box) {
		*range = { 0, source_size };
		return CacheCopyResult::COPY;
	}

	if (left >= right)
		return CacheCopyResult::NOTHING;

	if (right > source_size)
		return CacheCopyResult::UNCACHED;

	*range = { left, static_cast<size_t>(right) - left };

	return CacheCopyResult::COPY;
}

// A snapshot made from one copy has no other source for the bytes the copy did not write,
// so only a copy of the whole buffer may start one.
inline bool copy_covers_buffer(const size_t dst_offset, const size_t size, const size_t byte_width)
{
	return !dst_offset && size == byte_width;
}

// The part of a cached snapshot that a view at offset with the given size may read; a size of 0 means the rest.
// Script-sized values are cut to the snapshot, and the sums are not done in 32 bits.
inline bool clamp_cache_view(const size_t source_size, const size_t offset, const size_t size, CacheCopyRange *view)
{
	if (offset >= source_size)
		return false;

	const size_t rest = source_size - offset;

	*view = { offset, size && size < rest ? size : rest };

	return true;
}

// The source bytes of a region copy that lands at the start of the destination; false when there is nothing to copy.
// stride is the element size when either side is a structured buffer, which D3D11 copies only by whole elements.
inline bool clamp_region_copy(const size_t source_size, const size_t destination_size, const size_t stride,
		const size_t offset, const size_t requested_size, CacheCopyRange *range)
{
	if (!clamp_cache_view(source_size, offset, requested_size, range))
		return false;

	if (range->size > destination_size)
		range->size = destination_size;

	if (stride)
		range->size -= range->size % stride;

	return range->size != 0;
}

// The bytes to copy so that a range of a buffer can be read back: D3D11 copies a constant buffer only whole,
// and a structured buffer only by whole elements. A stride of 0 takes the range as it is.
inline CacheCopyRange widen_readback_range(const CacheCopyRange &range, const size_t byte_width,
		const size_t stride, const bool whole_buffer)
{
	if (whole_buffer)
		return { 0, byte_width };

	if (!stride)
		return range;

	const size_t first = range.offset / stride * stride;
	const size_t end = (range.offset + range.size + stride - 1) / stride * stride;

	return { first, (end < byte_width ? end : byte_width) - first };
}

// How many of value_count consecutive floats at byte_offset are inside a buffer of byte_width bytes.
// The offset is a scripted index times 4, so it can be above 32 bits.
inline size_t readable_value_count(const size_t byte_width, const uint64_t byte_offset, const size_t value_count)
{
	if (byte_offset >= byte_width)
		return 0;

	const size_t rest = (byte_width - static_cast<size_t>(byte_offset)) / sizeof(float);

	return rest < value_count ? rest : value_count;
}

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

namespace xxmi {

// A private copy of the data, zero-filled to at least byte_width.
// The initial data is shared between pool elements, so padding it must not reallocate it in place.
inline std::vector<unsigned char> pad_buffer_data(const void *data, const size_t size, const size_t byte_width)
{
	std::vector<unsigned char> padded(std::max(size, byte_width), 0);

	if (size)
		std::memcpy(padded.data(), data, size);

	return padded;
}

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

// A spatial hash depends on three floats and the cell size.
// The region runs from the first of the floats to the last, so a write to any of them overlaps it.
struct SpatialHashKey
{
	uint64_t ptr;
	uint32_t offset;
	uint32_t size;
	uint32_t index_x;
	uint32_t index_y;
	uint32_t index_z;
	uint32_t cell_size_bits; // A NaN would not compare equal to itself

	bool operator==(const SpatialHashKey &) const = default;
};

// The indexes count floats, and the last float must end within 4 GiB.
inline SpatialHashKey make_spatial_hash_key(const uint64_t ptr,
		const uint32_t index_x, const uint32_t index_y, const uint32_t index_z, const float cell_size)
{
	const uint32_t first = (std::min)({index_x, index_y, index_z});
	const uint32_t last = (std::max)({index_x, index_y, index_z});
	constexpr uint32_t float_size = sizeof(float);

	return { ptr, first * float_size, (last - first + 1) * float_size,
			index_x, index_y, index_z, std::bit_cast<uint32_t>(cell_size) };
}

struct SpatialHashKeyHasher
{
	size_t operator()(const SpatialHashKey &key) const
	{
		uint64_t hash = key.ptr;

		for (const uint32_t field : { key.index_x, key.index_y, key.index_z, key.cell_size_bits }) {
			hash = (hash ^ field) * 0x9E3779B97F4A7C15ull;
			hash ^= hash >> 32;
		}

		return static_cast<size_t>(hash);
	}
};

}
