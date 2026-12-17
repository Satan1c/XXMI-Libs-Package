#pragma once

#include "GraphicsApi.h"
#include "GraphicsMetadata.h"

namespace xxmi {

enum class GraphicsEventType {
	Standalone,
	Draw,
	Dispatch,
	Present,
	ClearView,
	Resource,
};

struct GraphicsEvent {
	GraphicsApi api = GraphicsApi::None;
	GraphicsEventType type = GraphicsEventType::Standalone;
	// Borrowed for the duration of dispatch.
	const DrawMetadata *draw = nullptr;
};

}
