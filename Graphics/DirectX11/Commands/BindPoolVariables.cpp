// Include before util.h or any header that includes it,
// to get the pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "BindPoolVariables.h"
#include "CommandListLog.h"
#include "../D3D11Context.h"
#include "../../../Core/Variables/PoolVariableSnapshot.h"

#include <mutex>
#include <wrl/client.h>

class BindPoolVariablesCommand : public D3D11ScriptCommand {
public:
	BindPoolVariablesCommand(ResourceCopyTarget&& dst, CustomResourcePool* pool) :
		dst(std::move(dst)), pool(pool)
	{
		// The pool buffer is private, DYNAMIC and SRV-only, so it never aliases an output.
		// Map with WRITE_DISCARD is legal while it is bound or pending,
		// and the pending record holds its own reference, so binds need not be flushed first.
		keeps_binds = true;
	}

	void run(xxmi::ExecutionContext& context) override;

private:
	HRESULT EnsureBuffer(ID3D11Device1* device, UINT count);

	ResourceCopyTarget dst;
	CustomResourcePool* pool;
	std::mutex buffer_mutex;
	Microsoft::WRL::ComPtr<ID3D11Buffer> buffer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
	UINT buffer_count = 0;
};

static bool IsOwnedByDevice(ID3D11Buffer* buffer, ID3D11Device1* device)
{
	Microsoft::WRL::ComPtr<ID3D11Device> owner;
	buffer->GetDevice(owner.GetAddressOf());

	// Only IUnknown pointers are comparable for COM identity.
	Microsoft::WRL::ComPtr<IUnknown> owner_identity;
	Microsoft::WRL::ComPtr<IUnknown> device_identity;
	if (FAILED(owner.As(&owner_identity)) || FAILED(device->QueryInterface(IID_PPV_ARGS(device_identity.GetAddressOf()))))
		return false;

	return owner_identity.Get() == device_identity.Get();
}

HRESULT BindPoolVariablesCommand::EnsureBuffer(ID3D11Device1* device, UINT count)
{
	if (buffer && buffer_count == count && IsOwnedByDevice(buffer.Get(), device))
		return S_OK;

	D3D11_BUFFER_DESC desc = {};
	desc.ByteWidth = count * static_cast<UINT>(sizeof(float));
	desc.Usage = D3D11_USAGE_DYNAMIC;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;

	Microsoft::WRL::ComPtr<ID3D11Buffer> new_buffer;
	LockResourceCreationMode();
	HRESULT hr = device->CreateBuffer(&desc, nullptr, new_buffer.GetAddressOf());
	UnlockResourceCreationMode();
	if (FAILED(hr))
		return hr;

	D3D11_SHADER_RESOURCE_VIEW_DESC view_desc = {};
	view_desc.Format = DXGI_FORMAT_R32_FLOAT;
	view_desc.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	view_desc.Buffer.NumElements = count;

	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> new_view;
	hr = device->CreateShaderResourceView(new_buffer.Get(), &view_desc, new_view.GetAddressOf());
	if (FAILED(hr))
		return hr;

	buffer_count = count;
	buffer = std::move(new_buffer);
	view = std::move(new_view);
	return S_OK;
}

void BindPoolVariablesCommand::run(xxmi::ExecutionContext& context)
{
	CommandListState* state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	std::vector<float> values;
	if (!pool->SnapshotVariableValues(values)) {
		LogOverlayW(LOG_WARNING, L"Invalid variable pool buffer size\n - [%ls]\n", ini_line.c_str());
		return;
	}

	std::lock_guard<std::mutex> lock(buffer_mutex);

	HRESULT hr = EnsureBuffer(state->mOrigDevice1, static_cast<UINT>(values.size()));
	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Failed to create variable pool buffer (hr=0x%08X)\n - [%ls]\n", hr, ini_line.c_str());
		return;
	}

	D3D11_MAPPED_SUBRESOURCE mapped = {};
	hr = state->mOrigContext1->Map(buffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped);
	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Failed to map variable pool buffer (hr=0x%08X)\n - [%ls]\n", hr, ini_line.c_str());
		return;
	}

	memcpy(mapped.pData, values.data(), values.size() * sizeof(float));
	state->mOrigContext1->Unmap(buffer.Get(), 0);

	dst.SetResource(state, ResourceCopyInfo(buffer.Get(), view.Get()));
}

CommandListCommand* ParsePoolVariableBinding(ResourceCopyTarget& dst, const wstring& value, const wstring* ini_namespace)
{
	if (dst.type != ResourceCopyTargetType::SHADER_RESOURCE
		|| dst.evaluation_mode != ResourceCopyTargetEvaluationMode::RESOURCE
		|| dst.slot_expression || !xxmi::core::IsPoolBindingValue(value))
		return nullptr;

	CustomResourcePool* pool = FindCustomResourcePool(value.substr(1), ini_namespace);
	if (!pool)
		return nullptr;

	return new BindPoolVariablesCommand(std::move(dst), pool);
}
