#pragma once

#include "../../Graphics/Common/GraphicsEvent.h"

namespace xxmi {

class ExecutionContext {
public:
	explicit ExecutionContext(GraphicsEvent event = {}) : event(event) {}
	virtual ~ExecutionContext() = default;
	virtual bool SkipDraw() { return false; }

	const GraphicsEvent event;
	bool post = false;
	bool aborted = false;
	int recursion = 0;
};

}
