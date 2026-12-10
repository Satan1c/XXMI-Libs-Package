#pragma once

#include "GraphicsApi.h"

namespace xxmi {

// Minimal contract every graphics backend satisfies. Deliberately not a
// god-interface: identity, the run entry point and lifecycle only. Host and
// hook dispatch talk to this; backends own their native object models.
class GraphicsBackend {
public:
	virtual ~GraphicsBackend() = default;

	virtual GraphicsApi api() const = 0;
	virtual const wchar_t *name() const = 0;

	// program/context are the backend's own ScriptProgram / ExecutionContext
	// subclass; the void pointers keep this header free of Script/ and
	// graphics-SDK includes. Backends downcast in run_script.
	virtual void run_script(void *program, void *context) = 0;

	virtual void reload() {}
	virtual void reset() {}
};

// Backends self-register via static initializers, the same pattern as the
// CommandParser span. find() returns nullptr on a miss; callers must log and
// disable the backend - never fall back silently.
class BackendRegistry {
public:
	static void register_backend(const GraphicsBackend *backend);
	static const GraphicsBackend *find(GraphicsApi api);
};

}
