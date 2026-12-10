#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace xxmi {
namespace core {

// Pure hash math moved from Graphics/DirectX11/Resources/ResourceHash.cpp and
// Graphics/DirectX11/util.h. Same results as the originals, std only.

inline float BitCastToFloat(uint32_t bits)
{
	float value;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

inline uint32_t BitCastToUint(float bits)
{
	uint32_t value;
	std::memcpy(&value, &bits, sizeof(value));
	return value;
}

float EncodeFloat30(uint32_t hash);
uint64_t HashPointer(const void *p);
uint32_t HashUnsigned32(uint32_t u);

// Software CRC-32C (Castagnoli). Same results as crc32c_append from
// ThirdPartyLibs/CRC32C, which needs windows.h and SSSE3.2 intrinsics and so
// cannot be shared. Only the byte sequence matters here, not speed: the
// backend keeps the hardware path for its own callers.
uint32_t crc32c(uint32_t seed, const void *buffer, size_t length);

// Shader file name hash. Starts at 0, not the standard FNV offset basis -
// shaders already hashed in the field depend on this exact behaviour.
uint64_t fnv_64_buf(const void *buf, size_t len);

// Spatial grid packing (ResourceHash.cpp grid half).
struct GridPos
{
	uint32_t x;
	uint32_t y;
	uint32_t z;
};

uint32_t PackCellCoords(float x, float y, float z, float cell_size);
GridPos UnpackCellCoords(uint32_t packed);
uint32_t SpatialDistanceChebyshev(const GridPos &a, const GridPos &b);

// std::popcount instead of the MSVC-only __popcnt64.
unsigned HammingDistance(uint64_t a, uint64_t b);

}
}
