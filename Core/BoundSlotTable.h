#pragma once

#include <cstdint>

namespace xxmi {

// The count that OMSetRenderTargets* passes to leave the render targets and depth view, or the UAVs, as they are.
constexpr uint32_t kKeepBinding = 0xffffffffu;

// D3D11 drops a call whose slot range runs past the table (and the debug layer reports it), so the context keeps its bindings.
constexpr bool RangeFits(const uint32_t first, const uint32_t num, const uint32_t slots)
{
	return first <= slots && num <= slots - first;
}

// A mirror of the slots one Set* family fills, as untyped pointers:
// one body serves every table, and the typed callers only cast.
// A bit per slot says whether the mirror is trusted; an unknown slot is fetched from the real context on its first read.
// This is a view: the storage lives in a PointerTable.
class PointerSlots {
	void **mValue;
	uint64_t *mKnown;
	unsigned mSlots;

	void SetKnown(unsigned first, unsigned num, bool on) const;

public:
	PointerSlots(void **value, uint64_t *known, const unsigned slots) : mValue(value), mKnown(known), mSlots(slots) {}

	[[nodiscard]] unsigned Slots() const { return mSlots; }

	[[nodiscard]] bool IsKnown(unsigned slot) const;
	[[nodiscard]] bool IsRangeKnown(unsigned first, unsigned num) const;

	// Known, and holding exactly this item: an unknown slot never matches, whatever it may hold.
	bool IsKnownAs(unsigned slot, const void *item) const;

	// A Set* call: only [first, first + num) changes, and a null array unbinds it.
	// A range running off the table is clamped.
	void SetRange(unsigned first, unsigned num, void *const *src);

	// As SetRange, for a device that takes fewer slots than the table holds:
	// a range past the cap is dropped by the runtime, which the mirror cannot predict, so it is marked unknown.
	void SetRangeWithinCap(unsigned first, unsigned num, void *const *src, unsigned cap);

	void NullFrom(unsigned first);
	void MarkUnknown(unsigned first, unsigned num);
	void MarkAllUnknown();

	// A bind of an input that shares its resource with an output comes out unbound,
	// which is not predicted: what is bound while an output may be, is read back to know.
	void MarkNonNullUnknown(unsigned first, unsigned num, void *const *items);

	void Reset();

	// The mirrored values of a range that is entirely known; false (and out untouched) otherwise.
	bool CopyIfKnown(unsigned first, unsigned num, void **out) const;
};

// The storage of one PointerSlots view.
template <unsigned N>
struct PointerTable {
	void *value[N] = {};
	uint64_t known[(N + 63) / 64] = {};

	PointerSlots View() { return PointerSlots(value, known, N); }
};

bool AnyNonNull(void *const *items, unsigned num);

// Asks the real context for [first, first + num) and fills out; context is the caller's.
using PointerGetter = void (*)(void *context, unsigned first, unsigned num, void **out);

enum class PointerRead {
	// A range D3D11 would reject: out is untouched, as a Get call leaves it.
	Rejected,
	// Answered from the mirror.
	Mirrored,
	// Asked the context, and the mirror keeps what it said.
	Fetched,
};

PointerRead ReadPointerRange(PointerSlots &table, unsigned first, unsigned num, void **out, PointerGetter get, void *context);

// OMSetRenderTargets: the views from num up are unbound.
// False for the keep sentinel, which also leaves the depth view alone.
bool ApplyRenderTargets(PointerSlots &rtvs, uint32_t num, void *const *views);

// The UAV half of OMSetRenderTargetsAndUnorderedAccessViews:
// the slots outside the new range keep their bindings.
void ApplyOutputMergerUavs(PointerSlots &uavs, uint32_t start, uint32_t num, void *const *views, unsigned cap);

// A UAV range past the device cap, which makes the runtime drop the whole OMSetRenderTargetsAndUnorderedAccessViews call.
bool OutputMergerUavsPastCap(uint32_t start, uint32_t num, unsigned cap);

// The mirror of a dropped call: the runtime may or may not have applied it, so whatever it could have set is unknown.
// True when the render targets were among those, so the caller marks the depth view too.
bool MarkDroppedOutputMerger(PointerSlots &rtvs, PointerSlots &uavs, uint32_t num_rtvs);

// A mirror of one piece of state that is bound or not as a whole.
template <typename T>
class BoundValue {
	T value = T();
	bool known = false;

public:
	[[nodiscard]] bool IsKnown() const { return known; }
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

} // namespace xxmi
