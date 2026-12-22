#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
#include <memory>
#include <cstdlib>

// Moved verbatim from Graphics/DirectX11/Resources/ResourceHash.h
// (lines 17-253 there). Std-only open-addressing map used by pool index tables.


namespace xxmi::core {

template<typename K, typename V, typename Hasher = std::hash<K>>
class FlatHashMap
{
public:
	// Entry represents a single slot in the hash table.
	// 'occupied' indicates whether the slot contains a valid key-value pair.
	// Empty slots are treated as termination points during probing.
	struct Entry {
		K key{};
		V value{};
		uint32_t generation = 0;
	};

	static size_t NextPow2(size_t v)
	{
		if (v <= 1) return 1;
		v--;
		v |= v >> 1;
		v |= v >> 2;
		v |= v >> 4;
		v |= v >> 8;
		v |= v >> 16;
		if constexpr (sizeof(size_t) == 8)
			v |= v >> 32;
		v++;
		return v;
	}

	// Constructs the hash map with an initial capacity.
	// - Capacity should ideally be a power of two for optimal performance
	//
	// - Larger initial capacity reduces need for rehashing
	explicit FlatHashMap(size_t initial_capacity = 1024)
	{
		// A table of one slot fills up, and a probe in a full table never ends:
		initial_capacity = NextPow2(std::max<size_t>(initial_capacity, 2));
		table.resize(initial_capacity);
		mask = initial_capacity - 1;
		count = 0;
		current_generation = 1; // 0 reserved as "empty"
	}

	// Inserts or updates a key-value pair.
	// Behavior:
	// - If the key already exists, its value is updated
	//
	// - Otherwise, a new entry is inserted
	//
	// Performance:
	// - Amortized O(1)
	//
	// - May trigger rehash if load factor exceeds threshold
	void insert(const K& key, const V& value)
	{
		// Maintain load factor <= 0.5
		if (count * 2 >= table.size()) {
			rehash(table.size() * 2);
		}

		size_t idx = hasher(key) & mask;

		while (true)
		{
			Entry& e = table[idx];

			// Empty slot (generation mismatch)
			if (e.generation != current_generation) {
				e.key = key;
				e.value = value;
				e.generation = current_generation;
				++count;
				return;
			}

			// Update existing
			if (e.key == key) {
				e.value = value;
				return;
			}

			idx = (idx + 1) & mask;
		}
	}

	// Finds a value by key.
	// Returns:
	// - true if found (value written to 'out')
	//
	// - false if not found
	//
	// Performance:
	// - Average O(1)
	//
	// - Depends on load factor and clustering
	bool find(const K& key, V& out) const
	{
		size_t idx = hasher(key) & mask;

		// Probe sequence
		while (true)
		{
			const Entry& e = table[idx];

			// Empty slot to key not present
			if (e.generation != current_generation)
				return false;

			if (e.key == key)
			{
				out = e.value;
				return true;
			}

			idx = (idx + 1) & mask;
		}
	}

	// Finds value by key (no copy, faster)
	V* find_ptr(const K& key)
	{
		size_t idx = hasher(key) & mask;

		while (true)
		{
			Entry& e = table[idx];

			if (e.generation != current_generation)
				return nullptr;

			if (e.key == key)
				return &e.value;

			idx = (idx + 1) & mask;
		}
	}

	// Erases a key using backward-shift deletion.
	//
	// Behavior:
	// - Removes the key if found
	//
	// - Shifts subsequent entries backward to preserve probe chains
	//
	// Performance:
	// - Average O(1)
	//
	// - Worst case O(cluster length)
	bool erase(const K& key)
	{
		size_t idx = hasher(key) & mask;

		// Find the entry
		while (true)
		{
			const Entry& e = table[idx];

			if (e.generation != current_generation)
				return false;

			if (e.key == key)
				break;

			idx = (idx + 1) & mask;
		}

		// Remove and compact the cluster
		size_t hole = idx;
		size_t next = (hole + 1) & mask;

		while (true)
		{
			Entry& e = table[next];

			// End of cluster
			if (e.generation != current_generation)
			{
				table[hole].generation = 0;
				break;
			}

			// Determine the natural bucket of this entry
			const size_t ideal = hasher(e.key) & mask;

			// Check if this entry can be moved into the hole.
			//
			// If its probe sequence crosses the hole, moving it back keeps lookup correctness.
			bool should_move;

			if (hole <= next)
			{
				// Normal non-wrapping case
				should_move = ideal <= hole || ideal > next;
			}
			else
			{
				// Wrapped cluster
				should_move = ideal <= hole && ideal > next;
			}

			if (should_move)
			{
				table[hole] = std::move(e);
				hole = next;
			}

			next = (next + 1) & mask;
		}

		--count;
		return true;
	}

	// Clears the hash map.
	// Behavior:
	// - Instead of touching memory, we just bump generation
	//
	// - Does NOT shrink capacity
	//
	// - Keeps allocated memory for reuse
	//
	// Performance:
	// - O(1) clear
	void clear()
	{
		++current_generation;
		count = 0;

		// Handle rare wraparound (very unlikely: 2^32 clears)
		if (current_generation == 0)
		{
			// Full reset fallback
			for (auto& e : table)
				e.generation = 0;

			current_generation = 1;
		}
	}

	// Returns the number of active entries.
	[[nodiscard]] size_t size() const
	{
		return count;
	}

	// Returns the total capacity of the table.
	[[nodiscard]] size_t capacity() const
	{
		return table.size();
	}

	// Iterates over active entries.
	template<typename F>
	void for_each(F&& fn)
	{
		for (const auto& e : table)
		{
			if (e.generation == current_generation)
				fn(e.key, e.value);
		}
	}

private:
	std::vector<Entry> table; // Contiguous storage for cache efficiency
	size_t count = 0;         // Number of active entries
	size_t mask = 0;
	uint32_t current_generation = 1;
	Hasher hasher;

	// Rehashes the table into a larger capacity.
	// Complexity:
	// - O(n)
	//
	// - Should happen infrequently if capacity is sized appropriately
	void rehash(size_t new_capacity)
	{
		// Allocate new table
		const std::vector<Entry> old = std::move(table);

		new_capacity = NextPow2(new_capacity);

		table.clear();
		table.resize(new_capacity);

		mask = new_capacity - 1;
		count = 0;

		// Reset generation space
		const uint32_t old_generation = current_generation;
		current_generation = 1;

		// Reinsert all valid entries
		for (const auto& e : old)
		{
			if (e.generation == old_generation)
			{
				insert(e.key, e.value);
			}
		}
	}
};


}

// Page-versioned region-hash cache moved from Graphics/DirectX11/Resources/ResourceHash.cpp
// (RegionHashesCache:2249) and ResourceHash.h
// (RegionHashKeyL2/HasherL2/RegionHashesCache:23-95).
// FlatHashMap + page-version invalidation; no COM, no globals.
//
// The key and its hasher are template parameters,
// so the backend keeps its RegionHashKeyL2/RegionHashKeyHasherL2 and tests can use a trivial key.
//
// Add sizes the cache as pages / (PAGE_SIZE / 2), floored at 2.
// 1.4.6 has no floor: buffers of 1-255 pages (256 bytes to 65,280) get a table of size 1.
// The second distinct region key looked up on such a buffer loops forever in find_ptr()
// (no empty slot ends the probe).
// Constant buffers in that range are ordinary, so the floor stays.



namespace xxmi {

template<typename Key, typename Hasher>
class PageVersionedCache
{
public:
	struct Entry {
		uint32_t hash = 0;
		uint32_t version = 0;
	};

	// Data cache invalidation step size in bytes (ResourceHash.h:76).
	static constexpr uint32_t PAGE_SIZE = 256;

	void Initialize(const size_t buffer_size)
	{
		if (data_size != buffer_size) {
			const auto num_pages = static_cast<uint32_t>((buffer_size + PAGE_SIZE - 1) / PAGE_SIZE);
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

	void Add(const Key &key, const uint32_t hash)
	{
		if (!cache)
			cache = std::make_unique<core::FlatHashMap<Key, Entry, Hasher>>(
				std::max<size_t>(page_versions.size() / (PAGE_SIZE / 2), 2));

		const uint32_t page = key.offset / PAGE_SIZE;
		if (page >= page_versions.size())
			return;

		Entry entry;
		entry.hash = hash;
		entry.version = span_version(key);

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

		// If the version of any page the region spans changed, this entry is stale:
		if (entry->version != span_version(key))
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
		std::ranges::fill(page_versions, 0);
	}

private:
	// Page versions only grow, so their sum over the region changes when any one page is written.
	uint32_t span_version(const Key &key) const
	{
		const uint64_t last_byte = static_cast<uint64_t>(key.offset) + (key.size ? key.size - 1 : 0);
		const size_t first_page = key.offset / PAGE_SIZE;
		const size_t last_page = std::min<size_t>(last_byte / PAGE_SIZE, page_versions.size() - 1);

		uint32_t sum = 0;
		for (size_t p = first_page; p <= last_page; ++p) {
			sum += page_versions[p];
		}

		return sum;
	}

	std::unique_ptr<core::FlatHashMap<Key, Entry, Hasher>> cache;
	std::vector<uint32_t> page_versions;
	size_t data_size = 0;
};

}

namespace xxmi {

struct FreeDeleter {
	void operator()(void *p) const { free(p); }
};

// Deleter for malloc'd snapshot buffers that can hand their memory over.
// Setting released stops it freeing a buffer that was moved to a SpareBuffer.
struct DataCacheDeleter {
	size_t capacity = 0;
	bool released = false;

	void operator()(void *p) const
	{
		if (!released)
			free(p);
	}
};

// One malloc'd buffer kept for reuse instead of a free and a malloc per use.
// Not thread safe: the owner guards it like the data it sits next to.
class SpareBuffer {
public:
	// Detaches the buffer if it holds at least size bytes. The caller owns it.
	uint8_t *Take(const size_t size)
	{
		if (!mBuffer || mCapacity < size)
			return nullptr;

		mCapacity = 0;
		return mBuffer.release();
	}

	// Takes ownership of buf, which must be malloc'd with capacity bytes.
	// Keeps the larger of buf and the current spare, freeing the other.
	void Give(uint8_t *buf, const size_t capacity)
	{
		if (!buf)
			return;

		if (mBuffer && mCapacity >= capacity) {
			free(buf);
			return;
		}

		mBuffer.reset(buf);
		mCapacity = capacity;
	}

	// Moves a snapshot's buffer here when nothing else shares it.
	// Shared snapshots (use_count > 1) and buffers not made with DataCacheDeleter are left alone.
	void Recycle(const std::shared_ptr<uint8_t[]> &snapshot)
	{
		auto *deleter = std::get_deleter<DataCacheDeleter>(snapshot);

		if (!deleter || snapshot.use_count() != 1)
			return;

		deleter->released = true;
		Give(snapshot.get(), deleter->capacity);
	}

private:
	std::unique_ptr<uint8_t, FreeDeleter> mBuffer;
	size_t mCapacity = 0;
};

} // namespace xxmi
