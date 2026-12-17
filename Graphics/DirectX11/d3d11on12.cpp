/*
 * Copyright (C) 2022 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include <d3d11.h>
#include <mutex>

#include "dll_log.hpp"
#include "hook_manager.hpp"

void WarnD3D12Unsupported()
{
	static std::once_flag warned;

	std::call_once(warned, [] {
		reshade::log::message(reshade::log::level::warning,
			"3DMigoto does not support DirectX 12 / D3D11On12; please set the game to use DirectX 11");
	});
}

// Still exported so a game that links it keeps loading;
// the real device is returned unwrapped and runs without 3DMigoto.
extern "C" HRESULT WINAPI D3D11On12CreateDevice(IUnknown *pDevice, UINT Flags, CONST D3D_FEATURE_LEVEL *pFeatureLevels, UINT FeatureLevels, IUnknown *CONST *ppCommandQueues, UINT NumQueues, UINT NodeMask, ID3D11Device **ppDevice, ID3D11DeviceContext **ppImmediateContext, D3D_FEATURE_LEVEL *pChosenFeatureLevel)
{
	WarnD3D12Unsupported();

	return reshade::hooks::call(D3D11On12CreateDevice)(pDevice, Flags, pFeatureLevels, FeatureLevels, ppCommandQueues, NumQueues, NodeMask, ppDevice, ppImmediateContext, pChosenFeatureLevel);
}
