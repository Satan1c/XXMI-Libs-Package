#pragma once

#include "../../Graphics/Common/GraphicsEvent.h"

namespace xxmi {

class ExecutionContext {
public:
	explicit ExecutionContext(GraphicsEvent event = {}) : event(event) {}
	virtual ~ExecutionContext() = default;
	virtual bool SkipDraw() { return false; }

	// Portable log hook for script commands. The DX11 backend overrides this
	// to route to FrameAnalysisLog with the recursion/extra-indent prefix;
	// other backends and the portable tests leave it as the default no-op.
	virtual void ScriptLog(const wchar_t *) {}

	const GraphicsEvent event;
	bool post = false;

	// Set by anything that changed an ini param, for the backend to upload once the run is over.
	bool update_params = false;
	bool aborted = false;
	int recursion = 0;
	int extra_indent = 0;
};

}
