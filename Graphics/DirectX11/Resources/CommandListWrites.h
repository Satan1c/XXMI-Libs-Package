#pragma once

#include "Core/BufferWriteList.h"

#include <atomic>
#include <d3d11_1.h>
#include <vector>
#include <wrl/client.h>

// The buffer writes recorded into a command list, attached to it as private data.
// D3D releases this with the command list, whether that was executed or not.
class CommandListWrites : public IUnknown
{
public:
	static HRESULT Attach(ID3D11CommandList *command_list, const xxmi::BufferWriteList &recorded);

	// Null for a command list without recorded writes.
	static Microsoft::WRL::ComPtr<CommandListWrites> Of(ID3D11CommandList *command_list);

	// Never changes after the attach, so any thread can read it without a lock.
	const std::vector<xxmi::BufferWrite> writes;

	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, _COM_Outptr_ void **ppvObject);
	ULONG STDMETHODCALLTYPE AddRef(void);
	ULONG STDMETHODCALLTYPE Release(void);

private:
	explicit CommandListWrites(const std::vector<xxmi::BufferWrite> &recorded) : writes(recorded) {}

	std::atomic_ulong ref = 0;
};
