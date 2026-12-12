#include "BoundSlotTable.h"

#include <cstring>

namespace xxmi {

static unsigned Clamp(unsigned slots, unsigned first, unsigned num)
{
	return first >= slots ? 0 : (num > slots - first ? slots - first : num);
}

void PointerSlots::SetKnown(unsigned first, unsigned num, bool on)
{
	num = Clamp(mSlots, first, num);

	for (unsigned slot = first; slot < first + num; slot++) {
		const uint64_t bit = 1ull << (slot % 64);
		if (on)
			mKnown[slot / 64] |= bit;
		else
			mKnown[slot / 64] &= ~bit;
	}
}

bool PointerSlots::IsKnown(unsigned slot) const
{
	return slot < mSlots && (mKnown[slot / 64] >> (slot % 64)) & 1;
}

bool PointerSlots::IsRangeKnown(unsigned first, unsigned num) const
{
	num = Clamp(mSlots, first, num);

	for (unsigned slot = first; slot < first + num; slot++) {
		if (!IsKnown(slot))
			return false;
	}
	return true;
}

bool PointerSlots::IsKnownAs(unsigned slot, const void *item) const
{
	return IsKnown(slot) && mValue[slot] == item;
}

void PointerSlots::SetRange(unsigned first, unsigned num, void *const *src)
{
	num = Clamp(mSlots, first, num);

	for (unsigned i = 0; i < num; i++)
		mValue[first + i] = src ? src[i] : nullptr;
	SetKnown(first, num, true);
}

void PointerSlots::SetRangeWithinCap(unsigned first, unsigned num, void *const *src, unsigned cap)
{
	if (RangeFits(first, num, cap))
		SetRange(first, num, src);
	else
		MarkUnknown(first, num);
}

void PointerSlots::NullFrom(unsigned first)
{
	SetRange(first, mSlots, nullptr);
}

void PointerSlots::MarkUnknown(unsigned first, unsigned num)
{
	SetKnown(first, num, false);
}

void PointerSlots::MarkAllUnknown()
{
	SetKnown(0, mSlots, false);
}

void PointerSlots::MarkNonNullUnknown(unsigned first, unsigned num, void *const *items)
{
	for (unsigned i = 0; items && i < num; i++) {
		if (items[i])
			MarkUnknown(first + i, 1);
	}
}

void PointerSlots::Reset()
{
	memset(mValue, 0, mSlots * sizeof(void *));
	SetKnown(0, mSlots, true);
}

bool PointerSlots::CopyIfKnown(unsigned first, unsigned num, void **out) const
{
	if (!RangeFits(first, num, mSlots) || !IsRangeKnown(first, num))
		return false;

	memcpy(out, mValue + first, num * sizeof(void *));
	return true;
}

bool AnyNonNull(void *const *items, unsigned num)
{
	for (unsigned i = 0; items && i < num; i++) {
		if (items[i])
			return true;
	}
	return false;
}

PointerRead ReadPointerRange(PointerSlots &table, unsigned first, unsigned num, void **out, PointerGetter get, void *context)
{
	if (!RangeFits(first, num, table.Slots()))
		return PointerRead::Rejected;

	if (table.CopyIfKnown(first, num, out))
		return PointerRead::Mirrored;

	get(context, first, num, out);
	table.SetRange(first, num, out);
	return PointerRead::Fetched;
}

bool ApplyRenderTargets(PointerSlots &rtvs, uint32_t num, void *const *views)
{
	if (num == kKeepBinding)
		return false;

	rtvs.SetRange(0, num, views);
	rtvs.NullFrom(num);
	return true;
}

void ApplyOutputMergerUavs(PointerSlots &uavs, uint32_t start, uint32_t num, void *const *views, unsigned cap)
{
	if (num == kKeepBinding)
		return;

	uavs.SetRangeWithinCap(start, num, views, cap);
}

bool OutputMergerUavsPastCap(uint32_t start, uint32_t num, unsigned cap)
{
	return num != kKeepBinding && !RangeFits(start, num, cap);
}

bool MarkDroppedOutputMerger(PointerSlots &rtvs, PointerSlots &uavs, uint32_t num_rtvs)
{
	uavs.MarkAllUnknown();

	// The kept render targets are not part of the call, so a drop leaves them as they were.
	if (num_rtvs == kKeepBinding)
		return false;

	rtvs.MarkAllUnknown();
	return true;
}

} // namespace xxmi
