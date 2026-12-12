// Host-test definitions of the backend seam in Core/Runtime/RuntimeBackend.h.

#include "RuntimeBackendStubs.h"

#include "../../Core/Runtime/RuntimeBackend.h"
#include "../../Core/Runtime/ScriptRuntime.h"
#include "../../Core/State/CoreState.h"

#include <array>
#include <vector>

CoreState &core_state()
{
	static CoreState state;
	return state;
}

namespace xxmi {

ScriptRunObserver *ScriptObserver()
{
	static ScriptRunObserver observer;
	return &observer;
}

float *IniParamSlot(std::size_t slot)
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

void RunOverrideProgram(ScriptProgram &program, bool post)
{
	override_runs.push_back({&program, post});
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

void SetMonotonicMs(std::uint64_t now_ms)
{
	monotonic_ms = now_ms;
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
