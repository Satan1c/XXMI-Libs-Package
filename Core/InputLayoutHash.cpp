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
		const InputElementDesc &element = pElements[i];

		if (element.SemanticName)
		{
			// Normalize semantic name the same way D3D11InputLayout does
			// (case-insensitive comparison):
			for (const char *p = element.SemanticName; *p; ++p)
			{
				char c = static_cast<char>(std::toupper(static_cast<unsigned char>(*p)));
				layoutHash = core::crc32c(layoutHash, &c, sizeof(c));
			}
		}

		layoutHash = core::crc32c(layoutHash, &element.SemanticIndex, sizeof(element.SemanticIndex));
		layoutHash = core::crc32c(layoutHash, &element.Format, sizeof(element.Format));
		layoutHash = core::crc32c(layoutHash, &element.InputSlot, sizeof(element.InputSlot));
		layoutHash = core::crc32c(layoutHash, &element.AlignedByteOffset, sizeof(element.AlignedByteOffset));
		layoutHash = core::crc32c(layoutHash, &element.InputSlotClass, sizeof(element.InputSlotClass));
		layoutHash = core::crc32c(layoutHash, &element.InstanceDataStepRate, sizeof(element.InstanceDataStepRate));
	}

	uint32_t signatureHash = 0;
	if (shaderSignature && signatureSize)
		signatureHash = core::crc32c(0, shaderSignature, signatureSize);

	return (static_cast<uint64_t>(signatureHash) << 32) | static_cast<uint64_t>(layoutHash);
}

}
