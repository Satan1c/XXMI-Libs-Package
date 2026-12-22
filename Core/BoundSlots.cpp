#include "Core/BoundSlots.h"
#include <cstring>
#include <cwchar>

namespace xxmi {

static unsigned Clamp(const unsigned slots, const unsigned first, const unsigned num)
{
	return first >= slots ? 0 : num > slots - first ? slots - first : num;
}

void PointerSlots::SetKnown(const unsigned first, unsigned num, const bool on) const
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

bool PointerSlots::IsKnown(const unsigned slot) const
{
	return slot < mSlots && (mKnown[slot / 64] >> (slot % 64)) & 1;
}

bool PointerSlots::IsRangeKnown(const unsigned first, unsigned num) const
{
	num = Clamp(mSlots, first, num);

	for (unsigned slot = first; slot < first + num; slot++) {
		if (!IsKnown(slot))
			return false;
	}
	return true;
}

bool PointerSlots::IsKnownAs(const unsigned slot, const void *item) const
{
	return IsKnown(slot) && mValue[slot] == item;
}

void PointerSlots::SetRange(const unsigned first, unsigned num, void *const *src)
{
	num = Clamp(mSlots, first, num);

	for (unsigned i = 0; i < num; i++)
		mValue[first + i] = src ? src[i] : nullptr;
	SetKnown(first, num, true);
}

void PointerSlots::SetRangeWithinCap(const unsigned first, const unsigned num, void *const *src, const unsigned cap)
{
	if (RangeFits(first, num, cap))
		SetRange(first, num, src);
	else
		MarkUnknown(first, num);
}

void PointerSlots::NullFrom(const unsigned first)
{
	SetRange(first, mSlots, nullptr);
}

void PointerSlots::MarkUnknown(const unsigned first, const unsigned num)
{
	SetKnown(first, num, false);
}

void PointerSlots::MarkAllUnknown()
{
	SetKnown(0, mSlots, false);
}

void PointerSlots::MarkOutsideUnknown(const unsigned first, const unsigned num)
{
	const unsigned end = first > mSlots || num > mSlots - first ? mSlots : first + num;

	MarkUnknown(0, first);
	MarkUnknown(end, mSlots - end);
}

void PointerSlots::MarkNonNullUnknown(const unsigned first, const unsigned num, void *const *items)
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

bool PointerSlots::CopyIfKnown(const unsigned first, const unsigned num, void **out) const
{
	if (!RangeFits(first, num, mSlots) || !IsRangeKnown(first, num))
		return false;

	memcpy(out, mValue + first, num * sizeof(void *));
	return true;
}

bool AnyNonNull(void *const *items, const unsigned num)
{
	for (unsigned i = 0; items && i < num; i++) {
		if (items[i])
			return true;
	}
	return false;
}

PointerRead ReadPointerRange(PointerSlots &table, const unsigned first, const unsigned num, void **out, const PointerGetter get, void *context)
{
	if (!RangeFits(first, num, table.Slots()))
		return PointerRead::Rejected;

	if (table.CopyIfKnown(first, num, out))
		return PointerRead::Mirrored;

	get(context, first, num, out);
	table.SetRange(first, num, out);
	return PointerRead::Fetched;
}

bool ApplyRenderTargets(PointerSlots &rtvs, const uint32_t num, void *const *views)
{
	if (num == kKeepBinding)
		return false;

	rtvs.SetRange(0, num, views);
	rtvs.NullFrom(num);
	return true;
}

void ApplyOutputMergerUavs(PointerSlots &uavs, const uint32_t start, const uint32_t num, void *const *views, const unsigned cap)
{
	if (num == kKeepBinding)
		return;

	uavs.SetRangeWithinCap(start, num, views, cap);
}

bool OutputMergerUavsPastCap(const uint32_t start, const uint32_t num, const unsigned cap)
{
	return num != kKeepBinding && !RangeFits(start, num, cap);
}

bool MarkDroppedOutputMerger(PointerSlots &rtvs, PointerSlots &uavs, const uint32_t num_rtvs)
{
	uavs.MarkAllUnknown();

	// The kept render targets are not part of the call, so a drop leaves them as they were.
	if (num_rtvs == kKeepBinding)
		return false;

	rtvs.MarkAllUnknown();
	return true;
}

} // namespace xxmi

namespace xxmi {

bool IsBindHazardBarrier(const wchar_t *key, const std::wstring &line)
{
	static constexpr const wchar_t *const flow_control_prefixes[] = { L"if ", L"elif ", L"else if " };

	for (const wchar_t *prefix : flow_control_prefixes) {
		if (!line.compare(0, wcslen(prefix), prefix))
			return true;
	}

	if (line == L"else" || line == L"endif")
		return true;

	// These run other command lists, whose binds are not followed.
	return !wcscmp(key, L"run") || !wcscmp(key, L"checktextureoverride");
}

}
