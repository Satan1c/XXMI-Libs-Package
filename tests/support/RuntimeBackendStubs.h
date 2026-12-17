#pragma once

// Test controls for the stubs in RuntimeBackendStubs.cpp.

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace xxmi {

class ScriptProgram;

namespace test {

void SetMonotonicMs(std::uint64_t now_ms);

struct OverrideProgramRun {
	const ScriptProgram *program;
	bool post;
};

// Every RunOverrideProgram call since the last ResetOverrideStubs, in order.
const std::vector<OverrideProgramRun> &OverrideProgramRuns();

// How many times UploadIniParams was called since the last reset.
unsigned IniParamUploads();

// What IniParamRows reports: the stub storage holds 16 rows of four floats.
void SetIniParamRows(std::size_t rows);

// Every LogOverlayWarning message since the last ResetOverrideStubs, in order.
const std::vector<std::wstring> &OverlayWarnings();

void ResetOverrideStubs();

}

}
