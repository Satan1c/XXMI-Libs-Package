// Host-test definitions of the backend seam in Core/Runtime/ScriptRuntime.h.

#include "tests/support/RuntimeBackendStubs.h"

#include "Core/Runtime/ScriptRuntime.h"
#include "Core/State/CoreState.h"

#include <array>
#include <utility>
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

static constexpr std::size_t STUB_INI_PARAM_ROWS = 16;
static std::size_t ini_param_rows = STUB_INI_PARAM_ROWS;
static std::vector<std::wstring> overlay_warnings;

std::size_t IniParamRows()
{
	return ini_param_rows;
}

void LogOverlayWarning(const std::wstring &message)
{
	overlay_warnings.push_back(message);
}

static std::uint64_t monotonic_ms = 0;

std::uint64_t MonotonicMs()
{
	return monotonic_ms;
}

static std::vector<test::OverrideProgramRun> override_runs;
static std::function<void(const test::OverrideProgramRun &)> override_program_hook;
static unsigned ini_param_uploads = 0;

void RunOverrideProgram(ScriptProgram &program, const bool post, PreSkips &pre_skips)
{
	const test::OverrideProgramRun run{.program = &program, .post = post, .pre_skips = &pre_skips};
	override_runs.push_back(run);

	if (override_program_hook)
		override_program_hook(run);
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

void SetOverrideProgramHook(std::function<void(const OverrideProgramRun &)> hook)
{
	override_program_hook = std::move(hook);
}

unsigned IniParamUploads()
{
	return ini_param_uploads;
}

void SetIniParamRows(const std::size_t rows)
{
	ini_param_rows = rows;
}

const std::vector<std::wstring> &OverlayWarnings()
{
	return overlay_warnings;
}

void ResetOverrideStubs()
{
	override_runs.clear();
	override_program_hook = nullptr;
	ini_param_uploads = 0;
	ini_param_rows = STUB_INI_PARAM_ROWS;
	overlay_warnings.clear();
}

}

}
