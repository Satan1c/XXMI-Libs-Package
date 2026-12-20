#pragma once

// Test controls for the stubs in RuntimeBackendStubs.cpp.

#include <cstdint>
#include <vector>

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
};

// Every RunOverrideProgram call since the last ResetOverrideStubs, in order.
const std::vector<OverrideProgramRun> &OverrideProgramRuns();

// How many times UploadIniParams was called since the last reset.
unsigned IniParamUploads();

void ResetOverrideStubs();

}

}
