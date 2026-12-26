#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <bit>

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

	// Binding a view of a resource that another slot of the same kind still holds makes the runtime null the older slot.
	// Which slot that is cannot be told from the call, so everything outside the bound range is read back.
	void MarkOutsideUnknown(unsigned first, unsigned num);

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

// Bind-hazard barrier detection moved from Graphics/DirectX11/Commands/ResourceBindCommands.cpp
// (IsBindHazardBarrier). Pure string logic: no COM, no globals.
// The backend keeps the BindHazardTracker
// (it needs ResourceCopyOperation from CommandList.h).


namespace xxmi {

// Lines after which the slots may hold something else,
// or which only some draws run: flow-control statements, else/endif,
// and the command-list runners (run,
// checktextureoverride) whose binds are not followed.
bool IsBindHazardBarrier(const wchar_t *key, const std::wstring &line);

}

namespace xxmi {

// A constant buffer window is given in constants:
// both ends are multiples of 16 of them, and the count is not zero.
inline bool ValidConstantBufferWindow(const uint32_t first, const uint32_t count, const uint32_t max_elements)
{
	return !(first % 16) && !(count % 16) && count && count <= max_elements;
}

// A XXSetConstantBuffers1 call is dropped by D3D11 when any of its windows is invalid.
inline bool ValidConstantBufferWindows(const uint32_t num, const uint32_t *first, const uint32_t *count, const uint32_t max_elements)
{
	for (uint32_t i = 0; i < num; i++) {
		if (!ValidConstantBufferWindow(first[i], count[i], max_elements))
			return false;
	}

	return true;
}

// The part of a constant buffer that a slot shows, in bytes; a size of 0 is all of it.
struct ConstantBufferWindow {
	uint32_t offset = 0;
	uint32_t size = 0;
};

// What a slot has to be given to show the same part of the buffer again.
// The runtime reports a buffer that was bound whole with a window over all of it,
// and a resource made from a file or by the ini records its data size, which need not be a valid window:
// both are bound whole.
inline ConstantBufferWindow WindowToRebind(const uint32_t offset, const uint32_t size, const uint32_t byte_width, const uint32_t max_elements)
{
	constexpr uint32_t constant_size = 16;

	const bool shows_all = !offset && size >= std::min(byte_width, max_elements * constant_size);
	const bool whole_constants = !(offset % constant_size) && !(size % constant_size);

	if (shows_all || !whole_constants
			|| !ValidConstantBufferWindow(offset / constant_size, size / constant_size, max_elements))
		return {};

	return { offset, size };
}

// The first slot at or after `from` that is dirty, or clean when want_dirty is false.
// slot_count when there is none.
inline unsigned NextDirtySlot(const uint64_t *dirty, const unsigned slot_count, unsigned from, const bool want_dirty)
{
	for (; from < slot_count; from++) {
		const uint64_t word = want_dirty ? dirty[from / 64] : ~dirty[from / 64];
		const uint64_t rest = word >> (from % 64);

		if (!rest) {
			from |= 63; // Nothing wanted in what is left of this word
			continue;
		}

		if (rest & 1)
			return from;
	}

	return slot_count;
}

// Marks the slots [first, first + count), and calls visit(first, count) for each run of them that was not marked yet.
template <typename Visit>
void MarkNewSlots(uint64_t *marked, const unsigned first, const unsigned count, Visit visit)
{
	const unsigned end = first + count;
	unsigned run = NextDirtySlot(marked, end, first, false);

	while (run < end) {
		const unsigned run_end = NextDirtySlot(marked, end, run, true);

		for (unsigned slot = run; slot < run_end; slot++)
			marked[slot / 64] |= 1ull << (slot % 64);
		visit(run, run_end - run);

		run = NextDirtySlot(marked, end, run_end, false);
	}
}

// Calls visit(first, count) for each run of marked slots, lowest first.
template <typename Visit>
void ForEachMarkedRun(const uint64_t *marked, const unsigned slot_count, Visit visit)
{
	unsigned run = NextDirtySlot(marked, slot_count, 0, true);

	while (run < slot_count) {
		const unsigned run_end = NextDirtySlot(marked, slot_count, run, false);

		visit(run, run_end - run);
		run = NextDirtySlot(marked, slot_count, run_end, true);
	}
}

// Calls visit with the index of each set bit, lowest first.
template <typename Visit>
void ForEachSetBit(uint64_t bits, Visit visit)
{
	for (; bits; bits &= bits - 1)
		visit(static_cast<unsigned>(std::countr_zero(bits)));
}

} // namespace xxmi

namespace xxmi {

enum class GpuWriteCategory : unsigned {
	COMPUTE,
	OUTPUT_MERGER,
	STREAM_OUTPUT,
	RENDER_TARGET,
};

constexpr unsigned kGpuWriteCategories = 4;

// The resources a context may write on the GPU, as untyped pointers, per way of binding them as an output.
// Entries are not owned.
class GpuWriteTargets {
public:
	// The UAV slots of both shader outputs; the stream output and the render targets hold only the first of them.
	static constexpr unsigned kMaxSlots = 64;
	static constexpr unsigned kStreamOutputSlots = 4;
	static constexpr unsigned kRenderTargetSlots = 8;

	static constexpr unsigned SlotsOf(const GpuWriteCategory category)
	{
		if (category == GpuWriteCategory::STREAM_OUTPUT)
			return kStreamOutputSlots;

		return category == GpuWriteCategory::RENDER_TARGET ? kRenderTargetSlots : kMaxSlots;
	}

	// A bind call: only [first, first + num) changes, a null array unbinds it, and a range running off the category is clamped.
	void SetRange(const GpuWriteCategory category, const unsigned first, const unsigned num, void *const *resources)
	{
		void **slots = mSlots[Index(category)];
		const unsigned capacity = SlotsOf(category);

		for (unsigned i = 0; i < num && first + i < capacity; i++)
			slots[first + i] = resources ? resources[i] : nullptr;

		Recount(category);
	}

	void Clear(const GpuWriteCategory category) { SetRange(category, 0, SlotsOf(category), nullptr); }

	void ClearAll()
	{
		Clear(GpuWriteCategory::COMPUTE);
		Clear(GpuWriteCategory::OUTPUT_MERGER);
		Clear(GpuWriteCategory::STREAM_OUTPUT);
		Clear(GpuWriteCategory::RENDER_TARGET);
	}

	[[nodiscard]] bool Any() const { return (mCounts[0] | mCounts[1] | mCounts[2] | mCounts[3]) != 0; }
	[[nodiscard]] bool Any(const GpuWriteCategory category) const { return mCounts[Index(category)] != 0; }

	// Copies the non-null entries of a category into out, which holds kMaxSlots pointers, and returns how many.
	unsigned Gather(const GpuWriteCategory category, void **out) const
	{
		const void *const *slots = mSlots[Index(category)];
		unsigned num = 0;

		for (unsigned slot = 0; slot < SlotsOf(category); slot++) {
			if (slots[slot])
				out[num++] = const_cast<void *>(slots[slot]);
		}
		return num;
	}

private:
	static constexpr unsigned Index(const GpuWriteCategory category) { return static_cast<unsigned>(category); }

	void Recount(const GpuWriteCategory category)
	{
		unsigned num = 0;

		for (unsigned slot = 0; slot < SlotsOf(category); slot++)
			num += mSlots[Index(category)][slot] != nullptr;
		mCounts[Index(category)] = num;
	}

	void *mSlots[kGpuWriteCategories][kMaxSlots] = {};
	unsigned mCounts[kGpuWriteCategories] = {};
};

} // namespace xxmi
