#pragma once

#include <cstdint>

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
