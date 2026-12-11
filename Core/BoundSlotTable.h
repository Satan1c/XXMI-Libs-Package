#pragma once

#include <cstdint>

namespace xxmi {

// The count that OMSetRenderTargets* passes to leave the render targets and depth view, or the UAVs, as they are.
constexpr uint32_t kKeepBinding = 0xffffffffu;

// D3D11 drops a call whose slot range runs past the table (and the debug layer reports it), so the context keeps its bindings.
constexpr bool RangeFits(uint32_t first, uint32_t num, uint32_t slots)
{
	return first <= slots && num <= slots - first;
}

// A mirror of the slots one Set* family fills.
// A bit per slot says whether the mirror is trusted; an unknown slot is fetched from the real context on its first read.
template <typename T, unsigned N>
class BoundSlots {
	static constexpr unsigned kWords = (N + 63) / 64;

	T value[N] = {};
	uint64_t known[kWords] = {};

	static unsigned Clamp(unsigned first, unsigned num)
	{
		return first >= N ? 0 : (num > N - first ? N - first : num);
	}

	void SetKnownBit(unsigned slot, bool on)
	{
		const uint64_t bit = 1ull << (slot % 64);
		if (on)
			known[slot / 64] |= bit;
		else
			known[slot / 64] &= ~bit;
	}

public:
	bool IsKnown(unsigned slot) const
	{
		return slot < N && (known[slot / 64] >> (slot % 64)) & 1;
	}

	bool IsRangeKnown(unsigned first, unsigned num) const
	{
		num = Clamp(first, num);
		for (unsigned i = first; i < first + num; i++) {
			if (!IsKnown(i))
				return false;
		}
		return true;
	}

	// A Set* call: only [first, first + num) changes, and a null array unbinds it.
	void SetRange(unsigned first, unsigned num, const T *src)
	{
		num = Clamp(first, num);
		for (unsigned i = 0; i < num; i++) {
			value[first + i] = src ? src[i] : T();
			SetKnownBit(first + i, true);
		}
	}

	void NullFrom(unsigned first)
	{
		SetRange(first, N, nullptr);
	}

	void MarkUnknown(unsigned first, unsigned num)
	{
		num = Clamp(first, num);
		for (unsigned i = 0; i < num; i++)
			SetKnownBit(first + i, false);
	}

	void MarkAllUnknown() { MarkUnknown(0, N); }

	void Reset() { SetRange(0, N, nullptr); }

	// The mirrored values of a range that is entirely known; false (and out untouched) otherwise.
	bool CopyIfKnown(unsigned first, unsigned num, T *out) const
	{
		if (first + num > N || !IsRangeKnown(first, num))
			return false;

		for (unsigned i = 0; i < num; i++)
			out[i] = value[first + i];
		return true;
	}

	// fetch(slot) asks the real context for one slot;
	// a slot past the mirror is always asked for, as the cap of some tables depends on the device.
	template <typename Fetch>
	T Read(unsigned slot, Fetch &&fetch)
	{
		if (slot >= N)
			return fetch(slot);

		if (!IsKnown(slot)) {
			value[slot] = fetch(slot);
			SetKnownBit(slot, true);
		}
		return value[slot];
	}
};

// A mirror of one piece of state that is bound or not as a whole.
template <typename T>
class BoundValue {
	T value = T();
	bool known = false;

public:
	bool IsKnown() const { return known; }
	void Set(const T &v) { value = v; known = true; }
	void Reset() { Set(T()); }
	void MarkUnknown() { known = false; }

	template <typename Fetch>
	T Read(Fetch &&fetch)
	{
		if (!known)
			Set(fetch());
		return value;
	}
};

// A bind of an input that shares its resource with an output comes out unbound,
// which is not predicted: what is bound while an output may be, is read back to know.
// The range has already passed RangeFits.
template <typename T, unsigned N>
void MarkNonNullUnknown(BoundSlots<T, N> &table, uint32_t first, uint32_t num, const T *items)
{
	for (uint32_t i = 0; items && i < num; i++) {
		if (items[i])
			table.MarkUnknown(first + i, 1);
	}
}

// OMSetRenderTargets: the views from num up are unbound, and the depth view is replaced.
template <typename T, unsigned N, typename D>
void ApplyRenderTargets(BoundSlots<T, N> &rtvs, BoundValue<D> &dsv, uint32_t num, const T *views, const D &depth)
{
	if (num == kKeepBinding)
		return;

	rtvs.SetRange(0, num, views);
	rtvs.NullFrom(num);
	dsv.Set(depth);
}

// The UAV half of OMSetRenderTargetsAndUnorderedAccessViews:
// the slots outside the new range keep their bindings.
template <typename T, unsigned N>
void ApplyOutputMergerUavs(BoundSlots<T, N> &uavs, uint32_t start, uint32_t num, const T *views)
{
	if (num == kKeepBinding)
		return;

	uavs.SetRange(start, num, views);
}

} // namespace xxmi
