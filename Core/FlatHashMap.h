#pragma once

// Moved verbatim from Graphics/DirectX11/Resources/ResourceHash.h (lines
// 17-253 there). Std-only open-addressing map used by pool index tables.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>

namespace xxmi::core {

template<typename K, typename V, typename Hasher = std::hash<K>>
class FlatHashMap
{
public:
	// Entry represents a single slot in the hash table.
	// 'occupied' indicates whether the slot contains a valid key-value pair.
	// Empty slots are treated as termination points during probing.
	struct Entry {
		K key;
		V value;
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
	// - Larger initial capacity reduces need for rehashing
	FlatHashMap(size_t initial_capacity = 1024)
	{
		initial_capacity = NextPow2(initial_capacity);
		table.resize(initial_capacity);
		mask = initial_capacity - 1;
		count = 0;
		current_generation = 1; // 0 reserved as "empty"
	}

	// Inserts or updates a key-value pair.
	// Behavior:
	// - If the key already exists, its value is updated
	// - Otherwise, a new entry is inserted
	// Performance:
	// - Amortized O(1)
	// - May trigger rehash if load factor exceeds threshold
	inline void insert(const K& key, const V& value)
	{
		// Maintain load factor <= 0.5
		if ((count * 2) >= table.size()) {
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
	// - false if not found
	// Performance:
	// - Average O(1)
	// - Depends on load factor and clustering
	inline bool find(const K& key, V& out) const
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
	inline V* find_ptr(const K& key)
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
	// - Shifts subsequent entries backward to preserve probe chains
	//
	// Performance:
	// - Average O(1)
	// - Worst case O(cluster length)
	inline bool erase(const K& key)
	{
		size_t idx = hasher(key) & mask;

		// Find the entry
		while (true)
		{
			Entry& e = table[idx];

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
			// If its probe sequence crosses the hole, moving it back
			// keeps lookup correctness.
			bool should_move;

			if (hole <= next)
			{
				// Normal non-wrapping case
				should_move = (ideal <= hole) || (ideal > next);
			}
			else
			{
				// Wrapped cluster
				should_move = (ideal <= hole) && (ideal > next);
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
	// - Does NOT shrink capacity
	// - Keeps allocated memory for reuse
	// Performance:
	// - O(1) clear
	inline void clear()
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
		for (auto& e : table)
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
	// - Should happen infrequently if capacity is sized appropriately
	void rehash(size_t new_capacity)
	{
		// Allocate new table
		std::vector<Entry> old = std::move(table);

		new_capacity = NextPow2(new_capacity);

		table.clear();
		table.resize(new_capacity);

		mask = new_capacity - 1;
		count = 0;

		// Reset generation space
		uint32_t old_generation = current_generation;
		current_generation = 1;

		// Reinsert all valid entries
		for (auto& e : old)
		{
			if (e.generation == old_generation)
			{
				insert(e.key, e.value);
			}
		}
	}
};


}
