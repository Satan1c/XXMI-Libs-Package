#include "Graphics/DirectX11/Resources/CommandListWrites.h"

#include <INITGUID.h>

using Microsoft::WRL::ComPtr;

// {0E2D9946-38F3-4C4E-B36E-60B52930C466}
DEFINE_GUID(CommandListWritesGuid,
0x0e2d9946, 0x38f3, 0x4c4e, 0xb3, 0x6e, 0x60, 0xb5, 0x29, 0x30, 0xc4, 0x66);

HRESULT CommandListWrites::Attach(ID3D11CommandList *command_list, const xxmi::BufferWriteList &recorded)
{
	const ComPtr<CommandListWrites> attached = new CommandListWrites(recorded.Writes());

	return command_list->SetPrivateDataInterface(CommandListWritesGuid, attached.Get());
}

ComPtr<CommandListWrites> CommandListWrites::Of(ID3D11CommandList *command_list)
{
	ComPtr<CommandListWrites> attached;
	CommandListWrites *found = nullptr;
	UINT size = sizeof(found);

	// GetPrivateData adds a reference to the interface it returns, which Attach takes over:
	if (SUCCEEDED(command_list->GetPrivateData(CommandListWritesGuid, &size, &found)))
		attached.Attach(found);

	return attached;
}

HRESULT STDMETHODCALLTYPE CommandListWrites::QueryInterface(REFIID riid, _COM_Outptr_ void **ppvObject)
{
	if (!ppvObject)
		return E_POINTER;

	if (!IsEqualIID(riid, IID_IUnknown)) {
		*ppvObject = nullptr;
		return E_NOINTERFACE;
	}

	AddRef();
	*ppvObject = this;
	return S_OK;
}

ULONG STDMETHODCALLTYPE CommandListWrites::AddRef(void)
{
	return ++ref;
}

ULONG STDMETHODCALLTYPE CommandListWrites::Release(void)
{
	const ULONG ret = --ref;

	if (ret == 0)
		delete this;

	return ret;
}
