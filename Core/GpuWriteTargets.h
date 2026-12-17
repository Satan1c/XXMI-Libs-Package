#pragma once

#include <cstdint>

namespace xxmi {

enum class GpuWriteCategory : unsigned {
	COMPUTE,
	OUTPUT_MERGER,
	STREAM_OUTPUT,
};

constexpr unsigned kGpuWriteCategories = 3;

// The resources a context may write on the GPU, as untyped pointers, per way of binding them as an output.
// Entries are not owned.
class GpuWriteTargets {
public:
	// The UAV slots of both shader outputs; the stream output holds only the first of them.
	static constexpr unsigned kMaxSlots = 64;
	static constexpr unsigned kStreamOutputSlots = 4;

	static constexpr unsigned SlotsOf(const GpuWriteCategory category)
	{
		return category == GpuWriteCategory::STREAM_OUTPUT ? kStreamOutputSlots : kMaxSlots;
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
	}

	[[nodiscard]] bool Any() const { return (mCounts[0] | mCounts[1] | mCounts[2]) != 0; }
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
	static constexpr unsigned Index(GpuWriteCategory category) { return static_cast<unsigned>(category); }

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
