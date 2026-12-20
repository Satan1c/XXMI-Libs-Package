#pragma once

#include <cstdint>

namespace xxmi {

enum class GraphicsApi {
	None,
	DirectX11,
	DirectX12,
	Vulkan,
};

}

namespace xxmi {

// The INI draw_type operand exposes these numeric values.
enum class DrawCall {
	Invalid                      = 0,
	Draw                         = 1,
	DrawIndexed                  = 2,
	DrawInstanced                = 3,
	DrawIndexedInstanced         = 4,
	DrawInstancedIndirect        = 5,
	DrawIndexedInstancedIndirect = 6,
	DrawAuto                     = 7,
	Dispatch                     = 8,
	DispatchIndirect             = 9,
};

struct DrawMetadata {
	DrawCall type = DrawCall::Invalid;

	std::uint32_t VertexCount = 0, IndexCount = 0, InstanceCount = 0;
	std::uint32_t FirstVertex = 0, FirstIndex = 0, FirstInstance = 0;
	std::uint32_t ThreadGroupCountX = 0, ThreadGroupCountY = 0, ThreadGroupCountZ = 0;
	std::uint32_t args_offset = 0;
};

}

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
