#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace xxmi::core {

// Pure hash math moved from Graphics/DirectX11/Resources/ResourceHash.cpp and Graphics/DirectX11/util.h.
// Same results as the originals, std only.

inline float BitCastToFloat(const uint32_t bits)
{
	return std::bit_cast<float>(bits);
}

inline uint32_t BitCastToUint(const float bits)
{
	return std::bit_cast<uint32_t>(bits);
}

float EncodeFloat30(uint32_t hash);
uint64_t HashPointer(const void *p);
uint32_t HashUnsigned32(uint32_t u);

// Software CRC-32C (Castagnoli).
// Same results as crc32c_append from ThirdPartyLibs/CRC32C,
// which needs windows.h and SSSE3.2 intrinsics and so cannot be shared.
// Only the byte sequence matters here, not speed:
// the backend keeps the hardware path for its own callers.
uint32_t crc32c(uint32_t seed, const void *buffer, size_t length);

// Shader file name hash. Starts at 0,
// not the standard FNV offset basis - shaders already hashed in the field depend on this exact behaviour.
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

// Core/InputLayoutHash.h

// Input-layout hash moved from Graphics/DirectX11/Resources/D3D11InputLayout.cpp
// (CalculateInputLayoutHash:9). The hardware crc32c_hw
// (nmmintrin.h) is replaced by the software xxmi::core::crc32c
// (Core/Hash.h:35), which produces identical results.
// The element desc is a POD mirror of D3D11_INPUT_ELEMENT_DESC with identical field order and types.


namespace xxmi {

struct InputElementDesc {
	const char *SemanticName;
	unsigned SemanticIndex;
	unsigned Format;              // DXGI_FORMAT
	unsigned InputSlot;
	unsigned AlignedByteOffset;
	unsigned InputSlotClass;      // D3D11_INPUT_CLASSIFICATION
	unsigned InstanceDataStepRate;
};

uint64_t CalculateInputLayoutHash(const InputElementDesc *pElements, unsigned numElements,
		const void *shaderSignature, size_t signatureSize);

}
