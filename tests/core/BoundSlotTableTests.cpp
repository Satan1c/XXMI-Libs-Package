#include "Core/BoundSlots.h"
#include "tests/test_support.h"

using namespace xxmi;

namespace {

struct Fake { int id; };

Fake a{1}, b{2}, c{3};

void *const pa = &a;
void *const pb = &b;
void *const pc = &c;

// A context that answers every slot with one pointer, and counts what it was asked.
struct Context {
	void *answer = nullptr;
	int calls = 0;
	unsigned first = 0;
	unsigned num = 0;
};

void Answer(void *context, const unsigned first, const unsigned num, void **out)
{
	auto *ctx = static_cast<Context *>(context);
	ctx->calls++;
	ctx->first = first;
	ctx->num = num;

	for (unsigned i = 0; i < num; i++)
		out[i] = ctx->answer;
}

// The one slot a read of [slot, slot + 1) gives:
void *Read(PointerSlots &table, const unsigned slot, Context &ctx)
{
	void *out[1] = {};
	ReadPointerRange(table, slot, 1, out, Answer, &ctx);
	return out[0];
}

}

int main()
{
	// Everything starts unknown, and a read fetches exactly the range asked, once:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		Context ctx;
		ctx.answer = pa;
		void *out[2] = {};

		EXPECT_FALSE(slots.IsKnown(3));
		EXPECT_TRUE(ReadPointerRange(slots, 3, 2, out, Answer, &ctx) == PointerRead::Fetched);
		EXPECT_TRUE(out[0] == pa && out[1] == pa);
		EXPECT_TRUE(ReadPointerRange(slots, 3, 2, out, Answer, &ctx) == PointerRead::Mirrored);
		EXPECT_EQ(ctx.calls, 1);
		EXPECT_EQ(ctx.first, 3u);
		EXPECT_EQ(ctx.num, 2u);
		EXPECT_FALSE(slots.IsKnown(2));
		EXPECT_FALSE(slots.IsKnown(5));
	}

	// A Set* call changes only its own range and marks it known:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		void *in[2] = { pa, pb };
		slots.SetRange(2, 2, in);

		EXPECT_FALSE(slots.IsKnown(1));
		EXPECT_TRUE(slots.IsRangeKnown(2, 2));
		EXPECT_FALSE(slots.IsKnown(4));

		void *out[2] = {};
		EXPECT_TRUE(slots.CopyIfKnown(2, 2, out));
		EXPECT_TRUE(out[0] == pa && out[1] == pb);
		EXPECT_FALSE(slots.CopyIfKnown(1, 2, out));
	}

	// A null entry unbinds, and a null array unbinds the whole range:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		Context ctx;
		ctx.answer = pb;
		void *in[3] = { pa, nullptr, pc };
		slots.SetRange(0, 3, in);
		EXPECT_TRUE(Read(slots, 1, ctx) == nullptr);

		slots.SetRange(0, 3, nullptr);
		EXPECT_TRUE(Read(slots, 0, ctx) == nullptr);
		EXPECT_TRUE(Read(slots, 2, ctx) == nullptr);
		EXPECT_EQ(ctx.calls, 0);
	}

	// A range running off the end is clamped instead of overrunning:
	{
		PointerTable<4> storage;
		PointerSlots slots = storage.View();
		void *in[4] = { pa, pa, pa, pa };
		slots.SetRange(2, 4, in);
		slots.SetRange(9, 1, in);

		EXPECT_TRUE(slots.IsRangeKnown(2, 2));
		EXPECT_FALSE(slots.IsKnown(4));
	}

	// Marking unknown drops the trust but a later read fetches fresh:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		Context ctx;
		ctx.answer = pc;
		slots.Reset();
		EXPECT_TRUE(slots.IsRangeKnown(0, 8));

		slots.MarkUnknown(2, 2);
		EXPECT_TRUE(slots.IsKnown(1));
		EXPECT_FALSE(slots.IsKnown(2));
		EXPECT_FALSE(slots.IsKnown(3));
		EXPECT_TRUE(slots.IsKnown(4));
		EXPECT_TRUE(Read(slots, 2, ctx) == pc);

		slots.MarkAllUnknown();
		EXPECT_FALSE(slots.IsKnown(0));
	}

	// Slots past the first word of the mask work (128 shader resource slots):
	{
		PointerTable<128> storage;
		PointerSlots slots = storage.View();
		void *in[1] = { pb };
		slots.SetRange(100, 1, in);

		EXPECT_TRUE(slots.IsKnown(100));
		EXPECT_FALSE(slots.IsKnown(36));
		EXPECT_FALSE(slots.IsKnown(101));
		EXPECT_FALSE(slots.IsKnown(128));

		slots.MarkUnknown(100, 1);
		EXPECT_FALSE(slots.IsKnown(100));
	}

	// A scalar is unknown until set or fetched:
	{
		BoundValue<void *> value;
		EXPECT_FALSE(value.IsKnown());
		EXPECT_TRUE(value.Read([] { return pa; }) == pa);
		EXPECT_TRUE(value.Read([] { return pb; }) == pa);

		value.MarkUnknown();
		EXPECT_TRUE(value.Read([] { return pb; }) == pb);

		value.Reset();
		EXPECT_TRUE(value.IsKnown());
		EXPECT_TRUE(value.Read([] { return pb; }) == nullptr);
	}

	// Render targets: the views from NumViews up are unbound and the depth view is replaced:
	{
		PointerTable<8> storage;
		PointerSlots rtvs = storage.View();
		BoundValue<void *> dsv;
		Context ctx;
		ctx.answer = pa;
		void *first[3] = { pa, pb, pc };
		if (ApplyRenderTargets(rtvs, 3, first))
			dsv.Set(pc);

		void *second[1] = { pb };
		if (ApplyRenderTargets(rtvs, 1, second))
			dsv.Set(nullptr);

		EXPECT_TRUE(Read(rtvs, 0, ctx) == pb);
		EXPECT_TRUE(Read(rtvs, 1, ctx) == nullptr);
		EXPECT_TRUE(Read(rtvs, 2, ctx) == nullptr);
		EXPECT_TRUE(rtvs.IsRangeKnown(0, 8));
		EXPECT_TRUE(dsv.IsKnown());
		EXPECT_TRUE(dsv.Read([] { return pa; }) == nullptr);
	}

	// The keep sentinel leaves the render targets and the depth view alone:
	{
		PointerTable<8> storage;
		PointerSlots rtvs = storage.View();
		BoundValue<void *> dsv;
		Context ctx;
		void *first[2] = { pa, pb };
		if (ApplyRenderTargets(rtvs, 2, first))
			dsv.Set(pc);

		EXPECT_FALSE(ApplyRenderTargets(rtvs, kKeepBinding, nullptr));
		EXPECT_TRUE(Read(rtvs, 1, ctx) == pb);
		EXPECT_TRUE(dsv.Read([] { return nullptr; }) == pc);
		EXPECT_EQ(ctx.calls, 0);
	}

	// UAVs: only the new range changes, and the sentinel keeps them all:
	{
		PointerTable<8> storage;
		PointerSlots uavs = storage.View();
		Context ctx;
		ctx.answer = pc;
		void *views[2] = { pa, pb };
		ApplyOutputMergerUavs(uavs, 4, 2, views, 8);

		EXPECT_TRUE(uavs.IsRangeKnown(4, 2));
		EXPECT_FALSE(uavs.IsKnown(3));
		EXPECT_FALSE(uavs.IsKnown(6));
		EXPECT_TRUE(Read(uavs, 5, ctx) == pb);

		ApplyOutputMergerUavs(uavs, 0, kKeepBinding, nullptr, 8);
		EXPECT_TRUE(uavs.IsRangeKnown(4, 2));
		EXPECT_FALSE(uavs.IsKnown(3));

		void *none[1] = { nullptr };
		ApplyOutputMergerUavs(uavs, 5, 1, none, 8);
		EXPECT_TRUE(Read(uavs, 4, ctx) == pa);
		EXPECT_TRUE(Read(uavs, 5, ctx) == nullptr);
		EXPECT_EQ(ctx.calls, 0);
	}

	// A range past the table is rejected and asks nobody, as D3D11 would reject the Get call:
	{
		PointerTable<4> storage;
		PointerSlots slots = storage.View();
		Context ctx;
		void *out[2] = { pa, pa };

		EXPECT_TRUE(ReadPointerRange(slots, 3, 2, out, Answer, &ctx) == PointerRead::Rejected);
		EXPECT_TRUE(ReadPointerRange(slots, 9, 0, out, Answer, &ctx) == PointerRead::Rejected);
		EXPECT_EQ(ctx.calls, 0);
		EXPECT_TRUE(out[0] == pa && out[1] == pa);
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
		PointerTable<8> storage;
		PointerSlots srvs = storage.View();
		Context ctx;
		ctx.answer = pb;
		srvs.Reset();
		srvs.MarkAllUnknown();
		EXPECT_FALSE(srvs.IsKnown(0));

		void *in[3] = { pa, nullptr, pc };
		srvs.SetRange(2, 3, in);
		srvs.MarkNonNullUnknown(2, 3, in);

		EXPECT_FALSE(srvs.IsKnown(2));
		EXPECT_TRUE(srvs.IsKnown(3));
		EXPECT_FALSE(srvs.IsKnown(4));
		EXPECT_TRUE(Read(srvs, 3, ctx) == nullptr);
		EXPECT_TRUE(Read(srvs, 4, ctx) == pb);

		srvs.SetRange(0, 2, nullptr);
		srvs.MarkNonNullUnknown(0, 2, nullptr);
		EXPECT_TRUE(srvs.IsRangeKnown(0, 2));
	}

	// A reset binds nothing and trusts all of it:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		Context ctx;
		ctx.answer = pb;
		void *in[1] = { pa };
		slots.SetRange(0, 1, in);
		slots.Reset();

		EXPECT_TRUE(slots.IsRangeKnown(0, 8));
		EXPECT_TRUE(Read(slots, 0, ctx) == nullptr);
		EXPECT_EQ(ctx.calls, 0);
	}

	// A range past the device's own cap is dropped by the runtime, so it is not mirrored:
	{
		PointerTable<64> storage;
		PointerSlots uavs = storage.View();
		Context ctx;
		ctx.answer = pc;
		void *in[8] = { pa, pa, pa, pa, pa, pa, pa, pa };

		uavs.SetRangeWithinCap(0, 8, in, 8);
		EXPECT_TRUE(uavs.IsRangeKnown(0, 4));

		uavs.SetRangeWithinCap(6, 4, in, 8);
		EXPECT_FALSE(uavs.IsKnown(6));
		EXPECT_FALSE(uavs.IsKnown(9));
		EXPECT_TRUE(uavs.IsKnown(5));
		EXPECT_TRUE(Read(uavs, 7, ctx) == pc);
		EXPECT_EQ(ctx.calls, 1);

		uavs.SetRangeWithinCap(6, 4, in, 64);
		EXPECT_TRUE(uavs.IsRangeKnown(6, 4));
		EXPECT_TRUE(Read(uavs, 9, ctx) == pa);
		EXPECT_EQ(ctx.calls, 1);
	}

	// The output merger UAVs follow the same cap, and a kept range stays as it is:
	{
		PointerTable<64> storage;
		PointerSlots uavs = storage.View();
		void *in[4] = { pa, pb, pa, pb };

		ApplyOutputMergerUavs(uavs, 7, 2, in, 8);
		EXPECT_FALSE(uavs.IsKnown(7));
		EXPECT_FALSE(uavs.IsKnown(8));

		ApplyOutputMergerUavs(uavs, 6, 2, in, 8);
		EXPECT_TRUE(uavs.IsRangeKnown(6, 2));
		EXPECT_FALSE(uavs.IsKnown(8));

		ApplyOutputMergerUavs(uavs, 60, 4, in, 64);
		EXPECT_TRUE(uavs.IsRangeKnown(60, 4));
	}

	// A UAV range past the cap drops the whole call, so what it could have set is unknown:
	{
		EXPECT_TRUE(OutputMergerUavsPastCap(7, 2, 8));
		EXPECT_FALSE(OutputMergerUavsPastCap(6, 2, 8));
		EXPECT_FALSE(OutputMergerUavsPastCap(7, kKeepBinding, 8));

		PointerTable<8> rtv_storage;
		PointerTable<64> uav_storage;
		PointerSlots rtvs = rtv_storage.View();
		PointerSlots uavs = uav_storage.View();
		rtvs.SetRange(0, 2, nullptr);
		uavs.SetRange(0, 2, nullptr);

		EXPECT_TRUE(MarkDroppedOutputMerger(rtvs, uavs, 1));
		EXPECT_FALSE(rtvs.IsKnown(0));
		EXPECT_FALSE(uavs.IsKnown(0));

		rtvs.SetRange(0, 2, nullptr);
		EXPECT_FALSE(MarkDroppedOutputMerger(rtvs, uavs, kKeepBinding));
		EXPECT_TRUE(rtvs.IsRangeKnown(0, 2));
	}

	// Only a known slot can match, so an unknown one is always written:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();

		EXPECT_FALSE(slots.IsKnownAs(2, nullptr));

		slots.SetRange(2, 2, nullptr);
		EXPECT_TRUE(slots.IsKnownAs(2, nullptr));
		EXPECT_FALSE(slots.IsKnownAs(2, pa));

		void *in[1] = { pa };
		slots.SetRange(2, 1, in);
		EXPECT_TRUE(slots.IsKnownAs(2, pa));
		EXPECT_FALSE(slots.IsKnownAs(2, pb));

		slots.MarkUnknown(2, 1);
		EXPECT_FALSE(slots.IsKnownAs(2, pa));
		EXPECT_FALSE(slots.IsKnownAs(8, nullptr));
	}

	// A bind that may null an older slot of the same kind leaves only its own range known:
	{
		PointerTable<8> storage;
		PointerSlots slots = storage.View();
		void *in[2] = { pa, pb };
		slots.SetRange(0, 8, nullptr);
		slots.SetRange(3, 2, in);
		slots.MarkOutsideUnknown(3, 2);

		EXPECT_TRUE(slots.IsRangeKnown(3, 2));
		EXPECT_FALSE(slots.IsKnown(2));
		EXPECT_FALSE(slots.IsKnown(5));
		EXPECT_FALSE(slots.IsKnown(0));
		EXPECT_FALSE(slots.IsKnown(7));

		slots.MarkOutsideUnknown(6, 5);
		EXPECT_FALSE(slots.IsKnown(3));
	}

	// Anything bound counts, and a null array binds nothing:
	{
		void *none[2] = { nullptr, nullptr };
		void *some[2] = { nullptr, pa };

		EXPECT_FALSE(AnyNonNull(nullptr, 2));
		EXPECT_FALSE(AnyNonNull(none, 2));
		EXPECT_TRUE(AnyNonNull(some, 2));
		EXPECT_FALSE(AnyNonNull(some, 1));
	}

	return 0;
}
