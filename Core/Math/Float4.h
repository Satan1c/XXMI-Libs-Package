#pragma once

#include <type_traits>

namespace xxmi::core {

// Portable stand-in for DirectX::XMFLOAT4, so Core state needs no DirectXMath.
// The backend copies arrays of it into GPU buffers byte for byte:
// Graphics/DirectX11/globals.h asserts it matches XMFLOAT4.
struct Float4
{
	float x;
	float y;
	float z;
	float w;
};

static_assert(sizeof(Float4) == 4 * sizeof(float));
static_assert(alignof(Float4) == alignof(float));
static_assert(std::is_standard_layout_v<Float4>);
static_assert(std::is_trivially_copyable_v<Float4>);

}
