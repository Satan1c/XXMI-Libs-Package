#pragma once

namespace xxmi {

class ExecutionContext;

// Lets a backend hold a program back until what it depends on is ready,
// without the runtime knowing what that is.
class LoadGate {
public:
	virtual ~LoadGate() = default;

	// Called for each run of the program the gate is attached to, with that run's context;
	// false skips the whole run.
	virtual bool Allows(ExecutionContext &context, bool post) = 0;
};

}
