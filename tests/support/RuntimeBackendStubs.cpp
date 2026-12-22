// Host-test definitions of the backend seam in Core/Runtime/ScriptRuntime.h.

#include "tests/support/RuntimeBackendStubs.h"

#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"

#include <array>
#include <vector>

CoreState &core_state()
{
	static CoreState state;
	return state;
}

namespace xxmi {

static ScriptRunObserver *observer_override = nullptr;

ScriptRunObserver *ScriptObserver()
{
	static ScriptRunObserver observer;
	return observer_override ? observer_override : &observer;
}

float *IniParamSlot(const std::size_t slot)
{
	static std::array<float, 64> params{};
	return &params.at(slot);
}

static std::uint64_t monotonic_ms = 0;

std::uint64_t MonotonicMs()
{
	return monotonic_ms;
}

static std::vector<test::OverrideProgramRun> override_runs;
static unsigned ini_param_uploads = 0;

void RunOverrideProgram(ScriptProgram &program, const bool post, PreSkips &pre_skips)
{
	override_runs.push_back({.program = &program, .post = post, .pre_skips = &pre_skips});
}

void UploadIniParams()
{
	ini_param_uploads++;
}

void LogInfoMessage(const char *, ...)
{
}

void LogDebugMessage(const char *, ...)
{
}

namespace test {

void SetMonotonicMs(const std::uint64_t now_ms)
{
	monotonic_ms = now_ms;
}

void SetScriptObserver(ScriptRunObserver *observer)
{
	observer_override = observer;
}

const std::vector<OverrideProgramRun> &OverrideProgramRuns()
{
	return override_runs;
}

unsigned IniParamUploads()
{
	return ini_param_uploads;
}

void ResetOverrideStubs()
{
	override_runs.clear();
	ini_param_uploads = 0;
}

}

}
