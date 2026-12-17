#pragma once

#include <cstdint>
#include <string>

#include "../Ini/CustomResourceDesc.h"
#include "ResourceTargetParse.h"

namespace xxmi {

// What a layout element override leaves alone.
inline constexpr unsigned kLayoutValueUnchanged = UINT32_MAX;

// vb0->ElementFormat(BLENDINDICES, 0) = R16G16B16A16_FLOAT, or vb0->ElementOffset(...) = 8.
// The semantic index stays in dst's member arguments, as it is evaluated at run time.
struct LayoutElementSpec {
	ParsedResourceTarget dst;
	std::string semantic_name;
	unsigned input_slot = 0;
	DxgiFormatCode format = 0;
	unsigned aligned_byte_offset = kLayoutValueUnchanged;
};

}
