// Core/InputLayoutHash.cpp
#include "InputLayoutHash.h"

#include "Hash.h"

#include <algorithm>
#include <cctype>

namespace xxmi {

uint64_t CalculateInputLayoutHash(const InputElementDesc *pElements, const unsigned numElements,
		const void *shaderSignature, const size_t signatureSize)
{
	uint32_t layoutHash = core::crc32c(0, &numElements, sizeof(numElements));

	for (unsigned i = 0; i < numElements; ++i)
	{
		const auto &[semanticName, semanticIndex, format, inputSlot, alignedByteOffset, inputSlotClass, instanceDataStepRate] = pElements[i];

		if (semanticName)
		{
			// Normalize semantic name the same way D3D11InputLayout does
			// (case-insensitive comparison):
			for (const char *p = semanticName; *p; ++p)
			{
				char c = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
				layoutHash = core::crc32c(layoutHash, &c, sizeof(c));
			}
		}

		layoutHash = core::crc32c(layoutHash, &semanticIndex, sizeof(semanticIndex));
		layoutHash = core::crc32c(layoutHash, &format, sizeof(format));
		layoutHash = core::crc32c(layoutHash, &inputSlot, sizeof(inputSlot));
		layoutHash = core::crc32c(layoutHash, &alignedByteOffset, sizeof(alignedByteOffset));
		layoutHash = core::crc32c(layoutHash, &inputSlotClass, sizeof(inputSlotClass));
		layoutHash = core::crc32c(layoutHash, &instanceDataStepRate, sizeof(instanceDataStepRate));
	}

	uint32_t signatureHash = 0;
	if (shaderSignature && signatureSize)
		signatureHash = core::crc32c(0, shaderSignature, signatureSize);

	return (static_cast<uint64_t>(signatureHash) << 32) | static_cast<uint64_t>(layoutHash);
}

}
