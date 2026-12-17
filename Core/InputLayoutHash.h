// Core/InputLayoutHash.h
#pragma once

// Input-layout hash moved from
// Graphics/DirectX11/Resources/D3D11InputLayout.cpp
// (CalculateInputLayoutHash:9). The hardware crc32c_hw (nmmintrin.h) is
// replaced by the software xxmi::core::crc32c (Core/Hash.h:35), which
// produces identical results. The element desc is a POD mirror of
// D3D11_INPUT_ELEMENT_DESC with identical field order and types.

#include <cstddef>
#include <cstdint>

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
