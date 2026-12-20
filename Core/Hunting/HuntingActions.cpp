#include "Core/Hunting/HuntingActions.h"
#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"
#include <cstdint>

namespace xxmi::hunting {

namespace {

void PurgeStaleBuffers(std::set<uint32_t> &hashes, std::unordered_map<uint32_t, unsigned> &last_seen_frames,
		const unsigned frame_no, const int lifetime)
{
	for (auto it = last_seen_frames.begin(); it != last_seen_frames.end(); ) {
		const uint32_t hash = it->first;
		const unsigned last_frame = it->second;

		if (frame_no - last_frame > static_cast<unsigned>(lifetime)) {
			hashes.erase(hash);
			it = last_seen_frames.erase(it);
		} else {
			++it;
		}
	}
}

}

void TimeoutHuntingBuffers(HuntingState &hunting)
{
	hunting.mVisitedVertexBuffers.clear();
	hunting.mVisitedIndexBuffers.clear();
	hunting.mVisitedVertexShaders.clear();
	hunting.mVisitedPixelShaders.clear();
	hunting.mVisitedComputeShaders.clear();
	hunting.mVisitedGeometryShaders.clear();
	hunting.mVisitedDomainShaders.clear();
	hunting.mVisitedHullShaders.clear();
}

void PurgeStaleVisitedBuffers(HuntingState &hunting, const unsigned frame_no)
{
	PurgeStaleBuffers(hunting.mVisitedVertexBuffers, hunting.mVisitedVertexBuffersLastSeenFrame,
			frame_no, hunting.overlay_buffer_hash_lifetime);
	PurgeStaleBuffers(hunting.mVisitedIndexBuffers, hunting.mVisitedIndexBuffersLastSeenFrame,
			frame_no, hunting.overlay_buffer_hash_lifetime);
}

}

namespace xxmi::hunting {

void ToggleHunting(void *)
{
	HuntingState &hunting = core_state().hunting;

	if (hunting.hunting == HUNTING_MODE_ENABLED)
		hunting.hunting = HUNTING_MODE_SOFT_DISABLED;
	else
		hunting.hunting = HUNTING_MODE_ENABLED;

	LogInfoMessage("> Hunting toggled to %d\n", hunting.hunting);
}

void DisableFix(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("show_original pressed - switching to original shaders\n");
	state.hunting.fix_enabled = false;
}

void EnableFix(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("show_original released - switching to replaced shaders\n");
	state.hunting.fix_enabled = true;
}

void DisableDeferred(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("Disabling execution of deferred command lists\n");
	state.resources.deferred_contexts_enabled = false;
}

void EnableDeferred(void *)
{
	CoreState &state = core_state();

	if (!HuntingEnabled(state.hunting))
		return;

	LogInfoMessage("Enabling execution of deferred command lists\n");
	state.resources.deferred_contexts_enabled = true;
}

}

namespace xxmi::hunting {

void NextMarkingMode(void *)
{
	HuntingState &hunting = core_state().hunting;

	if (!HuntingEnabled(hunting))
		return;

	hunting.marking_mode = static_cast<MarkingMode>(static_cast<int>(hunting.marking_mode) + 1);

	if (hunting.marking_mode >= MarkingMode::INVALID)
		hunting.marking_mode = MarkingMode::SKIP;
}

}

namespace xxmi::hunting {

namespace {

void Tune(void *private_data, const float direction)
{
	CoreState &state = core_state();
	const auto index = reinterpret_cast<std::intptr_t>(private_data);

	if (!HuntingEnabled(state.hunting))
		return;

	state.runtime.gTuneValue[index] += direction * state.runtime.gTuneStep;
	LogInfoMessage("> Value %lld tuned to %f\n", static_cast<long long>(index + 1), state.runtime.gTuneValue[index]);
}

}

void TuneUp(void *private_data)
{
	Tune(private_data, 1.0f);
}

void TuneDown(void *private_data)
{
	Tune(private_data, -1.0f);
}

}
