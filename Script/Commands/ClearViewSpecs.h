#pragma once

#include <array>
#include <cstdint>

#include "ResourceTargetParse.h"

namespace xxmi {

// "clear = ResourceFoo 1.0 0.5 0.0 1.0", "clear = oD depth stencil 1 0" and the other clear forms.
struct ClearViewSpec {
	ParsedResourceTarget target;

	float depth_value = 0;
	uint8_t stencil_value = 0;

	// With neither of depth and stencil set, a depth stencil view clears both.
	bool clear_depth = false;
	bool clear_stencil = false;

	// The colour as floats for render targets and UAVs that clear as floats,
	// and as integers for the UAVs that do not, when the values looked like integers or "int" was given.
	std::array<float, 4> float_values{};
	std::array<unsigned, 4> uint_values{};
	bool clear_uav_uint = false;
};

}
