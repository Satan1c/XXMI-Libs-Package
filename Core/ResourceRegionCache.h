#pragma once

// Region-hash cache keyed by (resource, offset, size).
// Dropping one resource's entries never scans the whole table.
// Lookups stay a single FlatHashMap probe.
// Inserts, invalidations and clear() are the writers and take an internal lock,
// because they all touch keys_by_resource.
// Every access, readers included, must hold G->locks.mCriticalSection.
//
// Key needs ptr, offset and size members, and a region never has size 0.

#include "FlatHashMap.h"

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace xxmi::core {

template<typename Key, typename Hasher>
class ResourceRegionCache
{
public:
	// Passed as the size to drop every entry of a resource:
	static constexpr uint32_t ALL_REGIONS = UINT32_MAX;

	explicit ResourceRegionCache(size_t initial_capacity) :
		entries(initial_capacity)
	{}

	uint32_t *find_ptr(const Key &key)
	{
		return entries.find_ptr(key);
	}

	void insert(const Key &key, uint32_t hash)
	{
		std::lock_guard<std::mutex> guard(writers);

		if (uint32_t *existing = entries.find_ptr(key)) {
			*existing = hash;
			return;
		}

		entries.insert(key, hash);
		keys_by_resource[key.ptr].push_back(key);
	}

	// Drops every entry of `ptr` overlapping [offset, offset + size):
	// a stale hash must never outlive a write to those bytes.
	void invalidate(uint64_t ptr, uint32_t offset, const uint32_t size)
	{
		std::lock_guard<std::mutex> guard(writers);

		auto it = keys_by_resource.find(ptr);
		if (it == keys_by_resource.end())
			return;

		std::vector<Key> &keys = it->second;
		const uint64_t changed_end = static_cast<uint64_t>(offset) + size;

		auto kept_end = std::remove_if(keys.begin(), keys.end(), [&](const Key &key) {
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
		std::lock_guard<std::mutex> guard(writers);

		entries.clear();
		keys_by_resource.clear();
	}

private:
	std::mutex writers;
	FlatHashMap<Key, uint32_t, Hasher> entries;
	std::unordered_map<uint64_t, std::vector<Key>> keys_by_resource;
};

}
