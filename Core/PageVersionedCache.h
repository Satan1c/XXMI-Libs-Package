// Core/PageVersionedCache.h
#pragma once

// Page-versioned region-hash cache moved from
// Graphics/DirectX11/Resources/ResourceHash.cpp (RegionHashesCache:2249) and
// ResourceHash.h (RegionHashKeyL2/HasherL2/RegionHashesCache:23-95).
// FlatHashMap + page-version invalidation; no COM, no globals.
//
// The key and its hasher are template parameters so the backend keeps its
// RegionHashKeyL2/RegionHashKeyHasherL2 and tests can use a trivial key.
//
// Add sizes the cache as pages / (PAGE_SIZE / 2), floored at 2. Without the
// floor, buffers of 32.25KB-65,280 bytes (1-255 pages) give a size-0/1 table
// whose find_ptr() loops forever on a miss (no empty slot to terminate the
// probe); the floor keeps one probe slot free at load factor 0.5. Production
// buffers are >=64KB, so the floor only affects the previously-hanging range.

#include "FlatHashMap.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <vector>

namespace xxmi {

template<typename Key, typename Hasher>
class PageVersionedCache
{
public:
	struct Entry {
		uint32_t hash;
		uint32_t version;
	};

	// Data cache invalidation step size in bytes (ResourceHash.h:76).
	static constexpr uint32_t PAGE_SIZE = 256;

	void Initialize(const size_t buffer_size)
	{
		if (data_size != buffer_size) {
			const uint32_t num_pages = static_cast<uint32_t>((buffer_size + PAGE_SIZE - 1) / PAGE_SIZE);
			page_versions.assign(num_pages, 0);
			if (cache)
				cache->clear();
		}
		else
		{
			Clear();
		}

		data_size = buffer_size;
	}

	void Add(const Key &key, uint32_t hash)
	{
		if (!cache)
			cache = std::make_unique<core::FlatHashMap<Key, Entry, Hasher>>(
				std::max<size_t>(page_versions.size() / (PAGE_SIZE / 2), 2));

		const uint32_t page = key.offset / PAGE_SIZE;
		if (page >= page_versions.size())
			return;

		Entry entry;
		entry.hash = hash;
		entry.version = page_versions[page];

		cache->insert(key, entry);
	}

	uint32_t Get(const Key &key)
	{
		if (!cache)
			return 0;

		const uint32_t page = key.offset / PAGE_SIZE;
		if (page >= page_versions.size())
			return 0;

		const Entry *entry = cache->find_ptr(key);
		if (!entry)
			return 0;

		// If the page version changed, this entry is stale:
		if (entry->version != page_versions[page])
			return 0;

		return entry->hash;
	}

	size_t GetSize()
	{
		return cache ? cache->size() : 0;
	}

	// Invalidate a byte range by bumping page versions (O(pages), not O(entries)):
	void Invalidate(const uint32_t start, const uint32_t end)
	{
		if (page_versions.empty())
			return;

		const uint32_t start_page = start / PAGE_SIZE;
		if (start_page >= page_versions.size())
			return;

		uint32_t end_page = (end - 1) / PAGE_SIZE;
		end_page = std::min(end_page, static_cast<uint32_t>(page_versions.size()) - 1);

		if (start_page > end_page)
			return;

		for (uint32_t p = start_page; p <= end_page; ++p) {
			++page_versions[p];
		}
	}

	void Clear()
	{
		if (cache)
			cache->clear();
		std::fill(page_versions.begin(), page_versions.end(), 0);
	}

private:
	std::unique_ptr<core::FlatHashMap<Key, Entry, Hasher>> cache;
	std::vector<uint32_t> page_versions;
	size_t data_size = 0;
};

}
