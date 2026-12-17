#pragma once

#include <array>
#include <memory>
#include <optional>
#include <string>

#include "../../Core/Expressions/Expression.h"
#include "ResourceTargetParse.h"

namespace xxmi {

enum class DrawCommandType {
	INVALID,
	DRAW,
	DRAW_AUTO,
	DRAW_INDEXED,
	DRAW_INDEXED_INSTANCED,
	DRAW_INDEXED_INSTANCED_INDIRECT,
	DRAW_INSTANCED,
	DRAW_INSTANCED_INDIRECT,
	DISPATCH,
	DISPATCH_INDIRECT,

	// 3DMigoto special draw commands:
	FROM_CALLER,
	AUTO_VERTEX_COUNT,
	AUTO_INDEX_COUNT,
	AUTO_INDEX_INSTANCE_COUNT,
};

inline constexpr size_t kMaxDrawArguments = 5;

// "draw = 3, 0", "dispatchindirect = ResourceArgs, 16" and the other draw and dispatch keys.
struct DrawSpec {
	DrawCommandType type = DrawCommandType::INVALID;
	std::wstring section;

	// The first arguments are set, as many as the type takes:
	std::array<std::unique_ptr<Expression>, kMaxDrawArguments> args;
	std::optional<ParsedResourceTarget> indirect_buffer;
};

}
