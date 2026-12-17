// Pins the portable hunting logic in Core/Hunting against the behaviour it had in the DX11 backend.

#include "Core/Hunting/HuntingBuffers.h"
#include "Core/Hunting/HuntingToggles.h"
#include "Core/Hunting/MarkingModeCycle.h"
#include "Core/Hunting/SelectionCycle.h"
#include "Core/Hunting/TuneValues.h"
#include "Core/Hunting/VisitedBuffers.h"
#include "Core/State/CoreState.h"

#include <cstdint>
#include <cstdio>

static int failures = 0;

#define CHECK(cond) \
	do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

namespace hunting = xxmi::hunting;

static HuntingState &FreshHuntingState()
{
	CoreState &state = core_state();

	state.hunting = HuntingState();
	state.runtime = RuntimeState();
	state.resources = ResourceState();

	return state.hunting;
}

static void TestNextMarkingModeCyclesInEnumOrder()
{
	HuntingState &state = FreshHuntingState();
	state.hunting = HUNTING_MODE_ENABLED;
	state.marking_mode = MarkingMode::SKIP;

	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::ORIGINAL);
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::PINK);
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::MONO);
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::SKIP);
}

static void TestNextMarkingModeFromUnsetStartsAtSkip()
{
	HuntingState &state = FreshHuntingState();
	state.hunting = HUNTING_MODE_ENABLED;

	CHECK(state.marking_mode == MarkingMode::INVALID);
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::SKIP);
}

static void TestNextMarkingModeNeedsEnabledHunting()
{
	HuntingState &state = FreshHuntingState();
	state.marking_mode = MarkingMode::SKIP;

	state.hunting = HUNTING_MODE_SOFT_DISABLED;
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::SKIP);

	state.hunting = HUNTING_MODE_DISABLED;
	hunting::NextMarkingMode(nullptr);
	CHECK(state.marking_mode == MarkingMode::SKIP);
}

static void TestTuneStepsTheSelectedValue()
{
	HuntingState &state = FreshHuntingState();
	RuntimeState &runtime = core_state().runtime;
	state.hunting = HUNTING_MODE_ENABLED;
	runtime.gTuneStep = 0.5f;

	hunting::TuneUp(reinterpret_cast<void *>(static_cast<std::intptr_t>(2)));
	hunting::TuneUp(reinterpret_cast<void *>(static_cast<std::intptr_t>(2)));
	hunting::TuneDown(reinterpret_cast<void *>(static_cast<std::intptr_t>(3)));

	CHECK(runtime.gTuneValue[0] == 0.0f);
	CHECK(runtime.gTuneValue[1] == 0.0f);
	CHECK(runtime.gTuneValue[2] == 1.0f);
	CHECK(runtime.gTuneValue[3] == -0.5f);
}

static void TestTuneIsNotClamped()
{
	HuntingState &state = FreshHuntingState();
	RuntimeState &runtime = core_state().runtime;
	state.hunting = HUNTING_MODE_ENABLED;
	runtime.gTuneStep = 10.0f;

	hunting::TuneDown(nullptr);
	hunting::TuneDown(nullptr);

	CHECK(runtime.gTuneValue[0] == -20.0f);
}

static void TestTuneNeedsEnabledHunting()
{
	HuntingState &state = FreshHuntingState();
	RuntimeState &runtime = core_state().runtime;
	runtime.gTuneStep = 1.0f;

	state.hunting = HUNTING_MODE_SOFT_DISABLED;
	hunting::TuneUp(nullptr);
	hunting::TuneDown(reinterpret_cast<void *>(static_cast<std::intptr_t>(1)));

	CHECK(runtime.gTuneValue[0] == 0.0f);
	CHECK(runtime.gTuneValue[1] == 0.0f);
}

static void TestToggleHuntingCyclesBetweenEnabledStates()
{
	const HuntingState &state = FreshHuntingState();

	CHECK(state.hunting == HUNTING_MODE_DISABLED);
	hunting::ToggleHunting(nullptr);
	CHECK(state.hunting == HUNTING_MODE_ENABLED);
	hunting::ToggleHunting(nullptr);
	CHECK(state.hunting == HUNTING_MODE_SOFT_DISABLED);
	hunting::ToggleHunting(nullptr);
	CHECK(state.hunting == HUNTING_MODE_ENABLED);
}

static void TestShowOriginalSwitchesFixes()
{
	HuntingState &state = FreshHuntingState();
	state.hunting = HUNTING_MODE_ENABLED;

	hunting::DisableFix(nullptr);
	CHECK(!state.fix_enabled);
	hunting::EnableFix(nullptr);
	CHECK(state.fix_enabled);
}

static void TestShowOriginalNeedsEnabledHunting()
{
	HuntingState &state = FreshHuntingState();
	state.hunting = HUNTING_MODE_SOFT_DISABLED;

	hunting::DisableFix(nullptr);
	CHECK(state.fix_enabled);

	state.fix_enabled = false;
	hunting::EnableFix(nullptr);
	CHECK(!state.fix_enabled);
}

static void TestKillDeferredSwitchesDeferredContexts()
{
	HuntingState &state = FreshHuntingState();
	const ResourceState &resources = core_state().resources;
	state.hunting = HUNTING_MODE_ENABLED;

	CHECK(resources.deferred_contexts_enabled);
	hunting::DisableDeferred(nullptr);
	CHECK(!resources.deferred_contexts_enabled);
	hunting::EnableDeferred(nullptr);
	CHECK(resources.deferred_contexts_enabled);
}

static void TestKillDeferredNeedsEnabledHunting()
{
	HuntingState &state = FreshHuntingState();
	ResourceState &resources = core_state().resources;
	state.hunting = HUNTING_MODE_DISABLED;

	hunting::DisableDeferred(nullptr);
	CHECK(resources.deferred_contexts_enabled);

	resources.deferred_contexts_enabled = false;
	hunting::EnableDeferred(nullptr);
	CHECK(!resources.deferred_contexts_enabled);
}

static void TestTimeoutClearsVisitedSetsOnly()
{
	HuntingState &state = FreshHuntingState();
	state.mVisitedVertexBuffers = {1, 2};
	state.mVisitedIndexBuffers = {3};
	state.mVisitedVertexShaders = {4};
	state.mVisitedPixelShaders = {5};
	state.mVisitedComputeShaders = {6};
	state.mVisitedGeometryShaders = {7};
	state.mVisitedDomainShaders = {8};
	state.mVisitedHullShaders = {9};
	state.mVisitedVertexBuffersLastSeenFrame[1] = 10;
	state.mSelectedVertexBuffer = 1;
	state.mSelectedPixelShader = 5;
	state.mSelectedPixelShaderPos = 0;

	hunting::TimeoutHuntingBuffers(state);

	CHECK(state.mVisitedVertexBuffers.empty());
	CHECK(state.mVisitedIndexBuffers.empty());
	CHECK(state.mVisitedVertexShaders.empty());
	CHECK(state.mVisitedPixelShaders.empty());
	CHECK(state.mVisitedComputeShaders.empty());
	CHECK(state.mVisitedGeometryShaders.empty());
	CHECK(state.mVisitedDomainShaders.empty());
	CHECK(state.mVisitedHullShaders.empty());

	CHECK(state.mVisitedVertexBuffersLastSeenFrame.size() == 1);
	CHECK(state.mSelectedVertexBuffer == 1);
	CHECK(state.mSelectedPixelShader == 5);
	CHECK(state.mSelectedPixelShaderPos == 0);
}

static void TestPurgeDropsBuffersPastTheLifetime()
{
	HuntingState &state = FreshHuntingState();
	state.overlay_buffer_hash_lifetime = 2;
	state.mVisitedVertexBuffers = {1, 2, 3};
	state.mVisitedVertexBuffersLastSeenFrame = {{1, 7}, {2, 8}, {3, 10}};
	state.mVisitedIndexBuffers = {4, 5};
	state.mVisitedIndexBuffersLastSeenFrame = {{4, 6}, {5, 9}};

	hunting::PurgeStaleVisitedBuffers(state, 10);

	CHECK((state.mVisitedVertexBuffers == std::set<uint32_t>{2, 3}));
	CHECK(state.mVisitedVertexBuffersLastSeenFrame.size() == 2);
	CHECK(state.mVisitedVertexBuffersLastSeenFrame.count(1) == 0);
	CHECK(state.mVisitedIndexBuffers == std::set<uint32_t>{5});
	CHECK(state.mVisitedIndexBuffersLastSeenFrame.size() == 1);
	CHECK(state.mVisitedIndexBuffersLastSeenFrame.count(4) == 0);
}

static void TestPurgeKeepsBuffersWithoutLastSeenFrame()
{
	HuntingState &state = FreshHuntingState();
	state.overlay_buffer_hash_lifetime = 0;
	state.mVisitedVertexBuffers = {1};

	hunting::PurgeStaleVisitedBuffers(state, 100);

	CHECK(state.mVisitedVertexBuffers.size() == 1);
}

static void TestPurgeLifetimeZeroKeepsOnlyThisFrame()
{
	HuntingState &state = FreshHuntingState();
	state.overlay_buffer_hash_lifetime = 0;
	state.mVisitedIndexBuffers = {1, 2};
	state.mVisitedIndexBuffersLastSeenFrame = {{1, 9}, {2, 10}};

	hunting::PurgeStaleVisitedBuffers(state, 10);

	CHECK(state.mVisitedIndexBuffers == std::set<uint32_t>{2});
}

static void TestRegisterIndexBufferSkipsUnsetHashes()
{
	HuntingState &state = FreshHuntingState();

	hunting::RegisterVisitedIndexBufferNoLock(state, 5, 0);
	hunting::RegisterVisitedIndexBufferNoLock(state, 5, UINT32_MAX);

	CHECK(state.mVisitedIndexBuffers.empty());
	CHECK(state.mVisitedIndexBuffersLastSeenFrame.empty());
}

static void TestRegisterIndexBufferTracksLastSeenOnlyWithLifetime()
{
	HuntingState &state = FreshHuntingState();

	hunting::RegisterVisitedIndexBufferNoLock(state, 5, 0x1234);
	CHECK(state.mVisitedIndexBuffers.count(0x1234) == 1);
	CHECK(state.mVisitedIndexBuffersLastSeenFrame.empty());

	state.overlay_buffer_hash_lifetime = 0;
	hunting::RegisterVisitedIndexBufferNoLock(state, 6, 0x1234);
	CHECK(state.mVisitedIndexBuffers.size() == 1);
	CHECK(state.mVisitedIndexBuffersLastSeenFrame[0x1234] == 6);
}

static void TestRegisterVertexBufferSkipsUnsetHashes()
{
	HuntingState &state = FreshHuntingState();

	hunting::RegisterVisitedVertexBufferNoLock(state, 5, 0, 0);
	hunting::RegisterVisitedVertexBufferNoLock(state, 5, UINT32_MAX, 0);

	CHECK(state.mVisitedVertexBuffers.empty());
}

static void TestRegisterVertexBufferAcceptsEverySlotByDefault()
{
	HuntingState &state = FreshHuntingState();
	state.overlay_buffer_hash_lifetime = 0;

	CHECK(state.gSelectedVertexBufferSlotId == -1);
	hunting::RegisterVisitedVertexBufferNoLock(state, 9, 0xaa, 0);
	hunting::RegisterVisitedVertexBufferNoLock(state, 9, 0xbb, 5);

	CHECK((state.mVisitedVertexBuffers == std::set<uint32_t>{0xaa, 0xbb}));
	CHECK(state.mVisitedVertexBuffersLastSeenFrame[0xbb] == 9);
}

static void TestRegisterVertexBufferFiltersBySelectedSlot()
{
	HuntingState &state = FreshHuntingState();
	state.gSelectedVertexBufferSlotId = 2;

	hunting::RegisterVisitedVertexBufferNoLock(state, 1, 0xaa, 1);
	hunting::RegisterVisitedVertexBufferNoLock(state, 1, 0xbb, 2);

	CHECK(state.mVisitedVertexBuffers == std::set<uint32_t>{0xbb});
	CHECK(state.mVisitedVertexBuffersLastSeenFrame.empty());
}

static void TestSelectNextWrapsToTheFirstItem()
{
	const std::set<uint32_t> visited{10, 20, 30};
	uint32_t selected = 20;
	int pos = 1;

	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 30 && pos == 2);

	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 10 && pos == 0);
}

static void TestSelectPrevWrapsToTheLastItem()
{
	const std::set<uint32_t> visited{10, 20, 30};
	uint32_t selected = 20;
	int pos = 1;

	CHECK(hunting::SelectPrev(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 10 && pos == 0);

	CHECK(hunting::SelectPrev(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 30 && pos == 2);
}

static void TestSelectEmptySetLeavesTheSelection()
{
	const std::set<uint32_t> visited;
	uint32_t selected = 7;
	int pos = 3;

	CHECK(hunting::SelectNext(visited, selected, pos, true) == hunting::CycleOutcome::EMPTY);
	CHECK(hunting::SelectPrev(visited, selected, pos, true) == hunting::CycleOutcome::EMPTY);
	CHECK(selected == 7 && pos == 3);
}

static void TestSelectMissingSelectionStartsAtTheEnds()
{
	const std::set<uint32_t> visited{10, 20, 30};
	uint32_t selected = 25;
	int pos = 99;

	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::STARTED);
	CHECK(selected == 10 && pos == 0);

	selected = 25;
	CHECK(hunting::SelectPrev(visited, selected, pos, false) == hunting::CycleOutcome::STARTED);
	CHECK(selected == 30 && pos == 2);
}

static void TestSelectMissingSelectionSeeksTheNearestItem()
{
	const std::set<uint32_t> visited{10, 20, 30};
	uint32_t selected = 25;
	int pos = 99;

	CHECK(hunting::SelectNext(visited, selected, pos, true) == hunting::CycleOutcome::SEEKED);
	CHECK(selected == 30 && pos == 2);

	selected = 25;
	CHECK(hunting::SelectPrev(visited, selected, pos, true) == hunting::CycleOutcome::SEEKED);
	CHECK(selected == 20 && pos == 1);
}

static void TestSelectSeekWrapsPastTheEnds()
{
	const std::set<uint32_t> visited{10, 20, 30};
	uint32_t selected = 40;
	int pos = 99;

	CHECK(hunting::SelectNext(visited, selected, pos, true) == hunting::CycleOutcome::SEEKED);
	CHECK(selected == 10 && pos == 0);

	selected = 5;
	CHECK(hunting::SelectPrev(visited, selected, pos, true) == hunting::CycleOutcome::SEEKED);
	CHECK(selected == 30 && pos == 2);
}

static void TestSelectSingleItemStaysPut()
{
	const std::set<uint32_t> visited{10};
	uint32_t selected = 10;
	int pos = 0;

	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 10 && pos == 0);

	CHECK(hunting::SelectPrev(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == 10 && pos == 0);
}

static void TestSelectCyclesPointerItems()
{
	int resources[3] = {};
	const std::set<int *> visited{&resources[0], &resources[1], &resources[2]};
	int *selected = &resources[2];
	int pos = 2;

	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == &resources[0] && pos == 0);

	CHECK(hunting::SelectPrev(visited, selected, pos, false) == hunting::CycleOutcome::TRAVERSED);
	CHECK(selected == &resources[2] && pos == 2);

	selected = nullptr;
	CHECK(hunting::SelectNext(visited, selected, pos, false) == hunting::CycleOutcome::STARTED);
	CHECK(selected == &resources[0] && pos == 0);
}

int main()
{
	TestNextMarkingModeCyclesInEnumOrder();
	TestNextMarkingModeFromUnsetStartsAtSkip();
	TestNextMarkingModeNeedsEnabledHunting();
	TestTuneStepsTheSelectedValue();
	TestTuneIsNotClamped();
	TestTuneNeedsEnabledHunting();
	TestToggleHuntingCyclesBetweenEnabledStates();
	TestShowOriginalSwitchesFixes();
	TestShowOriginalNeedsEnabledHunting();
	TestKillDeferredSwitchesDeferredContexts();
	TestKillDeferredNeedsEnabledHunting();
	TestTimeoutClearsVisitedSetsOnly();
	TestPurgeDropsBuffersPastTheLifetime();
	TestPurgeKeepsBuffersWithoutLastSeenFrame();
	TestPurgeLifetimeZeroKeepsOnlyThisFrame();
	TestRegisterIndexBufferSkipsUnsetHashes();
	TestRegisterIndexBufferTracksLastSeenOnlyWithLifetime();
	TestRegisterVertexBufferSkipsUnsetHashes();
	TestRegisterVertexBufferAcceptsEverySlotByDefault();
	TestRegisterVertexBufferFiltersBySelectedSlot();
	TestSelectNextWrapsToTheFirstItem();
	TestSelectPrevWrapsToTheLastItem();
	TestSelectEmptySetLeavesTheSelection();
	TestSelectMissingSelectionStartsAtTheEnds();
	TestSelectMissingSelectionSeeksTheNearestItem();
	TestSelectSeekWrapsPastTheEnds();
	TestSelectSingleItemStaysPut();
	TestSelectCyclesPointerItems();

	if (failures) {
		std::fprintf(stderr, "%d check(s) failed\n", failures);
		return 1;
	}

	std::puts("HuntingTests passed");
	return 0;
}
