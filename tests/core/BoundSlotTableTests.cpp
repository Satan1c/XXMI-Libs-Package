#include "../../Core/BoundSlotTable.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

struct Fake { int id; };

const Fake a{1}, b{2}, c{3};

}

int main()
{
	// Everything starts unknown, and a read fetches exactly the slot asked, once:
	{
		BoundSlots<const Fake *, 8> slots;
		int fetches = 0;
		auto fetch = [&](unsigned slot) { fetches++; EXPECT_EQ(slot, 3u); return &a; };

		EXPECT_FALSE(slots.IsKnown(3));
		EXPECT_TRUE(slots.Read(3, fetch) == &a);
		EXPECT_TRUE(slots.Read(3, fetch) == &a);
		EXPECT_EQ(fetches, 1);
		EXPECT_FALSE(slots.IsKnown(2));
	}

	// A Set* call changes only its own range and marks it known:
	{
		BoundSlots<const Fake *, 8> slots;
		const Fake *in[2] = { &a, &b };
		slots.SetRange(2, 2, in);

		EXPECT_FALSE(slots.IsKnown(1));
		EXPECT_TRUE(slots.IsRangeKnown(2, 2));
		EXPECT_FALSE(slots.IsKnown(4));

		const Fake *out[2] = {};
		EXPECT_TRUE(slots.CopyIfKnown(2, 2, out));
		EXPECT_TRUE(out[0] == &a && out[1] == &b);
		EXPECT_FALSE(slots.CopyIfKnown(1, 2, out));
	}

	// A null entry unbinds, and a null array unbinds the whole range:
	{
		BoundSlots<const Fake *, 8> slots;
		const Fake *in[3] = { &a, nullptr, &c };
		slots.SetRange(0, 3, in);
		EXPECT_TRUE(slots.Read(1, [](unsigned) { return &b; }) == nullptr);

		slots.SetRange(0, 3, nullptr);
		EXPECT_TRUE(slots.Read(0, [](unsigned) { return &b; }) == nullptr);
		EXPECT_TRUE(slots.Read(2, [](unsigned) { return &b; }) == nullptr);
	}

	// A range running off the end is clamped instead of overrunning:
	{
		BoundSlots<const Fake *, 4> slots;
		const Fake *in[4] = { &a, &a, &a, &a };
		slots.SetRange(2, 4, in);
		slots.SetRange(9, 1, in);

		EXPECT_TRUE(slots.IsRangeKnown(2, 2));
		EXPECT_FALSE(slots.IsKnown(4));
	}

	// Marking unknown drops the trust but a later read fetches fresh:
	{
		BoundSlots<const Fake *, 8> slots;
		slots.Reset();
		EXPECT_TRUE(slots.IsRangeKnown(0, 8));

		slots.MarkUnknown(2, 2);
		EXPECT_TRUE(slots.IsKnown(1));
		EXPECT_FALSE(slots.IsKnown(2));
		EXPECT_FALSE(slots.IsKnown(3));
		EXPECT_TRUE(slots.IsKnown(4));
		EXPECT_TRUE(slots.Read(2, [](unsigned) { return &c; }) == &c);

		slots.MarkAllUnknown();
		EXPECT_FALSE(slots.IsKnown(0));
	}

	// Slots past the first word of the mask work (128 shader resource slots):
	{
		BoundSlots<const Fake *, 128> slots;
		const Fake *in[1] = { &b };
		slots.SetRange(100, 1, in);

		EXPECT_TRUE(slots.IsKnown(100));
		EXPECT_FALSE(slots.IsKnown(36));
		EXPECT_FALSE(slots.IsKnown(101));
		EXPECT_FALSE(slots.IsKnown(128));
	}

	// A scalar is unknown until set or fetched:
	{
		BoundValue<const Fake *> value;
		EXPECT_FALSE(value.IsKnown());
		EXPECT_TRUE(value.Read([] { return &a; }) == &a);
		EXPECT_TRUE(value.Read([] { return &b; }) == &a);

		value.MarkUnknown();
		EXPECT_TRUE(value.Read([] { return &b; }) == &b);

		value.Reset();
		EXPECT_TRUE(value.IsKnown());
		EXPECT_TRUE(value.Read([] { return &b; }) == nullptr);
	}

	// Render targets: the views from NumViews up are unbound and the depth view is replaced:
	{
		BoundSlots<const Fake *, 8> rtvs;
		BoundValue<const Fake *> dsv;
		const Fake *first[3] = { &a, &b, &c };
		ApplyRenderTargets(rtvs, dsv, 3, first, &c);

		const Fake *second[1] = { &b };
		ApplyRenderTargets(rtvs, dsv, 1, second, static_cast<const Fake *>(nullptr));

		EXPECT_TRUE(rtvs.Read(0, [](unsigned) { return &a; }) == &b);
		EXPECT_TRUE(rtvs.Read(1, [](unsigned) { return &a; }) == nullptr);
		EXPECT_TRUE(rtvs.Read(2, [](unsigned) { return &a; }) == nullptr);
		EXPECT_TRUE(rtvs.IsRangeKnown(0, 8));
		EXPECT_TRUE(dsv.IsKnown());
		EXPECT_TRUE(dsv.Read([] { return &a; }) == nullptr);
	}

	// The keep sentinel leaves the render targets and the depth view alone:
	{
		BoundSlots<const Fake *, 8> rtvs;
		BoundValue<const Fake *> dsv;
		const Fake *first[2] = { &a, &b };
		ApplyRenderTargets(rtvs, dsv, 2, first, &c);
		ApplyRenderTargets(rtvs, dsv, kKeepBinding, static_cast<const Fake *const *>(nullptr), static_cast<const Fake *>(nullptr));

		EXPECT_TRUE(rtvs.Read(1, [](unsigned) { return nullptr; }) == &b);
		EXPECT_TRUE(dsv.Read([] { return nullptr; }) == &c);
	}

	// UAVs: only the new range changes, and the sentinel keeps them all:
	{
		BoundSlots<const Fake *, 8> uavs;
		const Fake *views[2] = { &a, &b };
		ApplyOutputMergerUavs(uavs, 4, 2, views);

		EXPECT_TRUE(uavs.IsRangeKnown(4, 2));
		EXPECT_FALSE(uavs.IsKnown(3));
		EXPECT_FALSE(uavs.IsKnown(6));
		EXPECT_TRUE(uavs.Read(5, [](unsigned) { return nullptr; }) == &b);

		ApplyOutputMergerUavs(uavs, 0, kKeepBinding, static_cast<const Fake *const *>(nullptr));
		EXPECT_TRUE(uavs.IsRangeKnown(4, 2));
		EXPECT_FALSE(uavs.IsKnown(3));

		const Fake *none[1] = { nullptr };
		ApplyOutputMergerUavs(uavs, 5, 1, none);
		EXPECT_TRUE(uavs.Read(4, [](unsigned) { return nullptr; }) == &a);
		EXPECT_TRUE(uavs.Read(5, [](unsigned) { return &c; }) == nullptr);
	}

	// A slot past the mirror is fetched every time and never stored:
	{
		BoundSlots<const Fake *, 4> slots;
		int fetches = 0;
		auto fetch = [&](unsigned) { fetches++; return &a; };

		EXPECT_TRUE(slots.Read(9, fetch) == &a);
		EXPECT_TRUE(slots.Read(9, fetch) == &a);
		EXPECT_EQ(fetches, 2);
	}

	// A range that runs past the table fits no slot, whatever the sum does when it wraps:
	{
		EXPECT_TRUE(RangeFits(0, 8, 8));
		EXPECT_TRUE(RangeFits(8, 0, 8));
		EXPECT_FALSE(RangeFits(1, 8, 8));
		EXPECT_FALSE(RangeFits(9, 0, 8));
		EXPECT_FALSE(RangeFits(2, 0xffffffffu, 8));
		EXPECT_FALSE(RangeFits(0xfffffff0u, 0x20, 8));
	}

	// An output bind leaves the inputs unknown.
	// An input set while outputs may be bound keeps its null slots known and leaves the bound ones to be read back:
	{
		BoundSlots<const Fake *, 8> srvs;
		srvs.Reset();
		srvs.MarkAllUnknown();
		EXPECT_FALSE(srvs.IsKnown(0));

		const Fake *in[3] = { &a, nullptr, &c };
		srvs.SetRange(2, 3, in);
		MarkNonNullUnknown(srvs, 2, 3, in);

		EXPECT_FALSE(srvs.IsKnown(2));
		EXPECT_TRUE(srvs.IsKnown(3));
		EXPECT_FALSE(srvs.IsKnown(4));
		EXPECT_TRUE(srvs.Read(3, [](unsigned) { return &b; }) == nullptr);
		EXPECT_TRUE(srvs.Read(4, [](unsigned) { return &b; }) == &b);

		srvs.SetRange(0, 2, nullptr);
		MarkNonNullUnknown(srvs, 0, 2, static_cast<const Fake *const *>(nullptr));
		EXPECT_TRUE(srvs.IsRangeKnown(0, 2));
	}

	// A reset binds nothing and trusts all of it:
	{
		BoundSlots<const Fake *, 8> slots;
		const Fake *in[1] = { &a };
		slots.SetRange(0, 1, in);
		slots.Reset();

		EXPECT_TRUE(slots.IsRangeKnown(0, 8));
		EXPECT_TRUE(slots.Read(0, [](unsigned) { return &b; }) == nullptr);
	}

	return 0;
}
