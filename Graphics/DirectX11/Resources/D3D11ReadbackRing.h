#pragma once

#include "Core/ReadbackRing.h"
#include "Core/ResourceRegions.h"

#include <array>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

struct Readback {
	xxmi::ReadbackRequest request;
	std::vector<float> values;
};

// The staging buffers of one store_async command on one immediate context. Nothing here waits for the GPU or flushes the context.
class D3D11ReadbackRing
{
public:
	// Drops the ring if the native device or context is another object, which an interface upgrade may cause.
	void UseContext(ID3D11Device *device, ID3D11DeviceContext *context);

	// Reads the newest finished copy into Finished():
	// S_FALSE when none has finished, an error when the ring has to be dropped.
	HRESULT Poll();
	[[nodiscard]] const Readback &Finished() const { return finished; }

	[[nodiscard]] bool IsFull() const { return !ring.FreeSlot(); }

	// Records a copy of value_count values at byte_offset, which must be inside the buffer, into a free slot.
	HRESULT Copy(ID3D11Buffer *buffer, UINT byte_offset, UINT value_count, float target_index);

	void Drop();

private:
	HRESULT ReserveBuffer(unsigned slot, UINT size);
	HRESULT ReadSlot(unsigned slot, const xxmi::ReadbackRequest &request, std::vector<float> *values);

	xxmi::ReadbackRing ring;
	Readback finished; // Kept between runs, so that a run does not allocate
	std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, xxmi::ReadbackRing::SLOT_COUNT> buffers;

	// Not owned: only compared, and the buffers keep the device and its immediate context alive.
	ID3D11Device *device = nullptr;
	ID3D11DeviceContext *context = nullptr;
};
