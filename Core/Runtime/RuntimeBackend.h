#pragma once

// Link-time seam: each graphics API DLL defines these in its own sources,
// and the host tests link the stubs in tests/support/RuntimeBackendStubs.cpp.

#include <cstddef>
#include <cstdint>

namespace xxmi {

class ScriptRunObserver;

// Instruments the nested lists a command runs, for profiling and block tracking.
ScriptRunObserver *ScriptObserver();

// The storage of one ini param component, as a flat index (IniParamRef::slot()).
float *IniParamSlot(std::size_t slot);

// Milliseconds on a clock that only moves forward, read live:
// input repeat and override transitions time themselves against it,
// not against the per-frame sample in TimingState.
std::uint64_t MonotonicMs();

}
