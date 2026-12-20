// Core/SlotCacheState.h
#pragma once

// SlotCache state machine moved from Graphics/DirectX11/Resources/SlotCache.h
// (Table/Has/Dirty:82-97) and SlotCache.cpp (assign/set_current/set_both:177-200, valid_window:151).
// The per-stage ID3D11DeviceContext1 dispatch and the COM GetType/GetDesc in can_share_call stay in the backend;
// this header is the testable bitset state machine,
// templated over the slot type with the ref-count/equality policy injected.

#include <bitset>
#include <cstdint>

namespace xxmi {

// The window-validity math (SlotCache.cpp:151-154), pure:
// A window is given in constants, both ends multiples of 16, nonzero count.
inline bool ValidConstantBufferWindow(const uint32_t first, const uint32_t count, const uint32_t max_elements)
{
	return !(first % 16) && !(count % 16) && count && count <= max_elements;
}

template<typename Slot, unsigned N, typename Policy>
class SlotTable
{
public:
	// Records a runtime-written value: current is set,
	// dirty is set unless the context is known to already hold the same value (SlotCache.cpp:188).
	void set_current(unsigned i, const Slot &slot)
	{
		Policy::assign(table.current[i], slot);
		table.has.set(i);
		table.dirty[i] = !(table.known[i] && Policy::same(table.context[i], slot));
	}

	// Records a value just read from the context: both sides hold it (SlotCache.cpp:197).
	void set_both(unsigned i, const Slot &slot)
	{
		Policy::assign(table.current[i], slot);
		Policy::assign(table.context[i], slot);
		table.has.set(i);
		table.known.set(i);
		table.dirty[i] = false;
	}

	bool has(unsigned i) const { return table.has[i]; }
	bool known(unsigned i) const { return table.known[i]; }
	bool dirty(unsigned i) const { return table.dirty[i]; }
	const Slot &current(unsigned i) const { return table.current[i]; }
	const Slot &context(unsigned i) const { return table.context[i]; }

	void clear_dirty() { table.dirty.reset(); }
	void clear_known() { table.known.reset(); }

private:
	struct Table {
		Slot current[N];
		Slot context[N];
		std::bitset<N> has;
		std::bitset<N> known;
		std::bitset<N> dirty;
	};

	Table table;
};

}
