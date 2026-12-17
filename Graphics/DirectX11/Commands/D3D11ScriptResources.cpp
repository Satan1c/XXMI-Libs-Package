#include "../../../Platform/Windows/Os/lock.h"

#include "../D3D11Device.h"
#include "CommandList.h"

#include <D3Dcompiler.h>

HRESULT xxmi::d3d11::D3D11Device::CreateIniParamResources()
{
	// No longer making this conditional. We are pretty well dependent on
	// the ini params these days and not creating this view might cause
	// issues with config reload.

	HRESULT ret;
	D3D11_SUBRESOURCE_DATA initialData;
	D3D11_TEXTURE1D_DESC desc;
	memset(&desc, 0, sizeof(D3D11_TEXTURE1D_DESC));

	// If we are resizing IniParams we must release the old versions:
	if (mIniResourceView) {
		long refcount = mIniResourceView->Release();
		mIniResourceView = nullptr;
		LogInfo("  releasing ini parameters resource view, refcount = %d\n", refcount);
	}
	if (mIniTexture) {
		long refcount = mIniTexture->Release();
		mIniTexture = nullptr;
		LogInfo("  releasing iniparams texture, refcount = %d\n", refcount);
	}

	if (G->config.iniParamsReserved > INI_PARAMS_SIZE_WARNING) {
		LogOverlay(LOG_NOTICE, "NOTICE: %d requested IniParams exceeds the recommended %d\n",
				G->config.iniParamsReserved, INI_PARAMS_SIZE_WARNING);
	}

	G->config_d3d11.iniParams.resize(G->config.iniParamsReserved);
	if (G->config_d3d11.iniParams.empty()) {
		LogInfo("  No IniParams used, skipping texture creation.\n");
		return S_OK;
	}

	LogInfo("  creating .ini constant parameter texture.\n");

	// Stuff the constants read from the .ini file into the subresource data structure, so
	// we can init the texture with them.
	initialData.pSysMem = G->config_d3d11.iniParams.data();
	initialData.SysMemPitch = sizeof(xxmi::core::Float4) * (UINT)G->config_d3d11.iniParams.size(); // Ignored for Texture1D, but still recommended for debugging

	desc.Width = (UINT)G->config_d3d11.iniParams.size();					// n texels, .rgba as a float4
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;				// float4
	desc.Usage = D3D11_USAGE_DYNAMIC;							// Read/Write access from GPU and CPU
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;				// As resource view, access via t120
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;				// allow CPU access for hotkeys
	desc.MiscFlags = 0;
	ret = _orig->CreateTexture1D(&desc, &initialData, &mIniTexture);
	if (FAILED(ret))
	{
		LogInfo("    CreateTexture1D call failed with result = %x.\n", ret);
		return ret;
	}
	LogInfo("    IniParam texture created, handle = %p\n", mIniTexture);

	// Since we need to bind the texture to a shader input, we also need a resource view.
	// The pDesc is set to nullptr so that it will simply use the desc format above.
	LogInfo("  creating IniParam resource view.\n");

	D3D11_SHADER_RESOURCE_VIEW_DESC descRV;
	memset(&descRV, 0, sizeof(D3D11_SHADER_RESOURCE_VIEW_DESC));

	ret = _orig->CreateShaderResourceView(mIniTexture, nullptr, &mIniResourceView);
	if (FAILED(ret))
	{
		LogInfo("   CreateShaderResourceView call failed with result = %x.\n", ret);
		return ret;
	}

	LogInfo("    Iniparams resource view created, handle = %p.\n", mIniResourceView);
	return S_OK;
}

void xxmi::d3d11::D3D11Device::CreatePinkHuntingResources()
{
	// Only create special pink mode PixelShader when requested.
	if (G->hunting.hunting && (G->hunting.marking_mode == MarkingMode::PINK || G->config.config_reloadable))
	{
		const char* hlsl =
			"float4 pshader() : SV_Target0"
			"{"
			"	return float4(1,0,1,1);"
			"}";

		ID3D10Blob* blob = nullptr;
		HRESULT hr = D3DCompile(hlsl, strlen(hlsl), "JustPink", nullptr, nullptr, "pshader", "ps_4_0", 0, 0, &blob, nullptr);
		LogInfo("  Created pink mode pixel shader: %d\n", hr);
		if (SUCCEEDED(hr))
		{
			hr = _orig->CreatePixelShader((DWORD*)blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, &G->hunting_d3d11.mPinkingShader);
			CleanupShaderMaps(G->hunting_d3d11.mPinkingShader);
			if (FAILED(hr))
				LogInfo("  Failed to create pinking pixel shader: %d\n", hr);
			blob->Release();
		}
	}
}

// With the addition of full DXGI support, this init sequence is too dangerous
// to do at object creation time.  The NV CreateHandleFromIUnknown calls back
// into this device, so we need to have it set up and ready.

void xxmi::d3d11::D3D11Device::Create3DMigotoResources()
{
	LogInfo("D3D11Device::Create3DMigotoResources(%s@%p) called.\n", type_name(this), this);

	LockResourceCreationMode();

	HRESULT hr_ini = CreateIniParamResources();
	if (FAILED(hr_ini))
		LogOverlay(LOG_WARNING, "WARNING: CreateIniParamResources failed: 0x%x\n", hr_ini);
	CreatePinkHuntingResources();

	UnlockResourceCreationMode();

	optimise_command_lists(this);
}
