// The slots the game bound: whole and partial binds, nulls, clearing, and the references held in between.
#include "Core/GameBindingTable.h"
#include "tests/test_support.h"

#include <memory>
#include <vector>

using namespace xxmi;

namespace {

constexpr unsigned kSlots = 8;

using Resource = std::shared_ptr<int>;
using Table = GameBindingTable<Resource, kSlots>;

// Binds as the game does: an array of resources from a first slot on.
void Bind(Table &table, const unsigned first, const std::vector<Resource> &resources)
{
	table.Set(first, static_cast<unsigned>(resources.size()), [&](const unsigned i) { return resources[i]; });
}

constexpr unsigned kMaxConstants = 4096;

// Binds one constant buffer to slot 0 as XXSetConstantBuffers1 does, unless D3D11 would drop the call.
void BindWindow(Table &table, const Resource &buffer, const unsigned *first_constant, const unsigned *constant_count)
{
	if (AppliesConstantBufferWindows(1, first_constant, constant_count, kMaxConstants))
		Bind(table, 0, { buffer });
}

// Whether a bind with this window replaces the buffer that slot 0 held.
bool WindowReplaces(const unsigned *first_constant, const unsigned *constant_count)
{
	Table table;
	const Resource next = std::make_shared<int>(2);

	Bind(table, 0, { std::make_shared<int>(1) });
	BindWindow(table, next, first_constant, constant_count);

	return table.Get(0) == next;
}

}

static void TestSlotsStartEmpty()
{
	const Table table;

	for (unsigned slot = 0; slot < kSlots; slot++)
		EXPECT_TRUE(table.Get(slot) == nullptr);
}

static void TestBindReplacesOnlyItsRange()
{
	Table table;
	const Resource a = std::make_shared<int>(1);
	const Resource b = std::make_shared<int>(2);
	const Resource c = std::make_shared<int>(3);

	Bind(table, 0, { a, a, a, a });
	Bind(table, 1, { b, c });

	EXPECT_TRUE(table.Get(0) == a);
	EXPECT_TRUE(table.Get(1) == b);
	EXPECT_TRUE(table.Get(2) == c);
	EXPECT_TRUE(table.Get(3) == a);
	EXPECT_TRUE(table.Get(4) == nullptr);
}

static void TestNullEmptiesASlot()
{
	Table table;
	const Resource a = std::make_shared<int>(1);

	Bind(table, 2, { a, a });
	Bind(table, 2, { nullptr });

	EXPECT_TRUE(table.Get(2) == nullptr);
	EXPECT_TRUE(table.Get(3) == a);
	EXPECT_EQ(a.use_count(), 2);
}

static void TestReplacedBindingIsReleased()
{
	Table table;
	const Resource a = std::make_shared<int>(1);
	const Resource b = std::make_shared<int>(2);

	Bind(table, 0, { a });
	EXPECT_EQ(a.use_count(), 2);

	Bind(table, 0, { a });
	EXPECT_EQ(a.use_count(), 2);

	Bind(table, 0, { b });
	EXPECT_EQ(a.use_count(), 1);
	EXPECT_EQ(b.use_count(), 2);
}

static void TestTableKeepsTheGamesResourceAlive()
{
	Table table;
	Resource a = std::make_shared<int>(1);
	const std::weak_ptr<int> watch = a;

	Bind(table, 0, { a });
	a.reset();
	EXPECT_FALSE(watch.expired());

	table.Clear();
	EXPECT_TRUE(watch.expired());
}

static void TestClearReleasesEverySlot()
{
	Table table;
	const Resource a = std::make_shared<int>(1);

	Bind(table, 0, { a });
	Bind(table, kSlots - 1, { a });
	table.Clear();

	EXPECT_EQ(a.use_count(), 1);
	EXPECT_TRUE(table.Get(0) == nullptr);
	EXPECT_TRUE(table.Get(kSlots - 1) == nullptr);

	Bind(table, 3, { a });
	EXPECT_TRUE(table.Get(3) == a);
}

static void TestDestructionReleases()
{
	const Resource a = std::make_shared<int>(1);

	{
		Table table;
		Bind(table, 0, { a, a });
		EXPECT_EQ(a.use_count(), 3);
	}

	EXPECT_EQ(a.use_count(), 1);
}

static void TestClearIfReleasesOnlyWhatItNames()
{
	Table table;
	const Resource back_buffer = std::make_shared<int>(1);
	const Resource texture = std::make_shared<int>(2);

	Bind(table, 0, { back_buffer, texture, nullptr, back_buffer });
	table.ClearIf([&](const Resource &bound) { return bound == back_buffer; });

	EXPECT_EQ(back_buffer.use_count(), 1);
	EXPECT_TRUE(table.Get(0) == nullptr);
	EXPECT_TRUE(table.Get(1) == texture);
	EXPECT_TRUE(table.Get(3) == nullptr);
}

static void TestCallPastTheLastSlotIsIgnored()
{
	Table table;
	const Resource a = std::make_shared<int>(1);

	Bind(table, kSlots - 1, { a, a });
	Bind(table, kSlots + 1, { a });
	table.Set(1, ~0u, [&](unsigned) { return a; });

	EXPECT_EQ(a.use_count(), 1);
	EXPECT_TRUE(table.Get(kSlots - 1) == nullptr);
	EXPECT_TRUE(table.Get(kSlots) == nullptr);
}

static void TestNullBufferWithAZeroWindowEmptiesTheSlot()
{
	Table table;
	const Resource a = std::make_shared<int>(1);
	const unsigned zero = 0;

	Bind(table, 0, { a });
	BindWindow(table, nullptr, &zero, &zero);

	EXPECT_TRUE(table.Get(0) == nullptr);
	EXPECT_EQ(a.use_count(), 1);
}

static void TestInvalidWindowKeepsTheSlot()
{
	const unsigned zero = 0;
	const unsigned unaligned = 8;
	const unsigned aligned = 16;
	const unsigned past_max = kMaxConstants + 16;

	EXPECT_TRUE(WindowReplaces(&aligned, &aligned));
	EXPECT_TRUE(WindowReplaces(&zero, &kMaxConstants));

	EXPECT_FALSE(WindowReplaces(&unaligned, &aligned));
	EXPECT_FALSE(WindowReplaces(&zero, &unaligned));
	EXPECT_FALSE(WindowReplaces(&zero, &past_max));
}

static void TestOneNullWindowArrayKeepsTheSlot()
{
	const unsigned aligned = 16;

	EXPECT_TRUE(WindowReplaces(nullptr, nullptr));
	EXPECT_FALSE(WindowReplaces(&aligned, nullptr));
	EXPECT_FALSE(WindowReplaces(nullptr, &aligned));
}

static void TestOneInvalidWindowDropsTheWholeCall()
{
	const unsigned first[] = { 0, 16, 8 };
	const unsigned counts[] = { 16, 0, 16 };

	EXPECT_TRUE(AppliesConstantBufferWindows(2, first, counts, kMaxConstants));
	EXPECT_FALSE(AppliesConstantBufferWindows(3, first, counts, kMaxConstants));
}

static void TestClosestSlot()
{
	const std::vector<unsigned> distances = { 65, 9, 4, 65, 4, 0 };
	const auto distance_of = [&](const unsigned slot) { return distances[slot]; };

	EXPECT_EQ(ClosestSlot(6, 16, distance_of), 5u);
	EXPECT_EQ(ClosestSlot(5, 16, distance_of), 2u);
	EXPECT_EQ(ClosestSlot(2, 9, distance_of), 1u);
	EXPECT_EQ(ClosestSlot(2, 8, distance_of), UINT_MAX);
	EXPECT_EQ(ClosestSlot(0, 16, distance_of), UINT_MAX);
}

int main()
{
	TestSlotsStartEmpty();
	TestBindReplacesOnlyItsRange();
	TestNullEmptiesASlot();

	TestReplacedBindingIsReleased();
	TestTableKeepsTheGamesResourceAlive();
	TestClearReleasesEverySlot();
	TestDestructionReleases();
	TestClearIfReleasesOnlyWhatItNames();

	TestCallPastTheLastSlotIsIgnored();
	TestNullBufferWithAZeroWindowEmptiesTheSlot();
	TestInvalidWindowKeepsTheSlot();
	TestOneNullWindowArrayKeepsTheSlot();
	TestOneInvalidWindowDropsTheWholeCall();
	TestClosestSlot();
	return 0;
}
