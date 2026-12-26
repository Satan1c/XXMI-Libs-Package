#pragma once

// Test controls for the stubs in RuntimeBackendStubs.cpp.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "Core/Runtime/ScriptRuntime.h"

namespace xxmi {

class ScriptProgram;
class ScriptRunObserver;

namespace test {

void SetMonotonicMs(std::uint64_t now_ms);

// Makes ScriptObserver() return this observer; nullptr restores the default one.
void SetScriptObserver(ScriptRunObserver *observer);

struct OverrideProgramRun {
	const ScriptProgram *program;
	bool post;
	const PreSkips *pre_skips;
};

// Every RunOverrideProgram call since the last ResetOverrideStubs, in order.
const std::vector<OverrideProgramRun> &OverrideProgramRuns();

// Called by every RunOverrideProgram until the next ResetOverrideStubs: stands in for the commands of the list.
void SetOverrideProgramHook(std::function<void(const OverrideProgramRun &)> hook);

// How many times UploadIniParams was called since the last reset.
unsigned IniParamUploads();

// What IniParamRows reports: the stub storage holds 16 rows of four floats.
void SetIniParamRows(std::size_t rows);

// Every LogOverlayWarning message since the last ResetOverrideStubs, in order.
const std::vector<std::wstring> &OverlayWarnings();

void ResetOverrideStubs();

}

}
