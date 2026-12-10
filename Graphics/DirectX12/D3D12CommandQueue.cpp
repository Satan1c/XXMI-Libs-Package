/*
 * Copyright (C) 2014 Patrick Mours
 * SPDX-License-Identifier: BSD-3-Clause OR MIT
 */

#include "D3D12CommandQueue.h"

#include <vector>

#include "com_ptr.hpp"
#include "d3d12/d3d12_command_queue.hpp"
#include "dxgi_swapchain.hpp"
#include "dll_log.hpp"

bool TryUnwrapD3D12CommandQueue(IUnknown *&device, com_ptr<IUnknown> &device_proxy)
{
	if (com_ptr<D3D12CommandQueue> command_queue_d3d12;
		SUCCEEDED(device->QueryInterface(&command_queue_d3d12)))
	{
		reshade::log::message(reshade::log::level::info, "    QueryDevice -> Hooked D3D12Device");
		device = command_queue_d3d12->_orig;
		device_proxy = std::move(reinterpret_cast<com_ptr<IUnknown> &>(command_queue_d3d12));
		return true;
	}

	return false;
}

DXGISwapChain *CreateD3D12SwapChainProxy(IDXGIFactory *factory, const com_ptr<IUnknown> &device_proxy,
		IDXGISwapChain *swapchain)
{
	if (com_ptr<IDXGISwapChain3> swapchain3;
		SUCCEEDED(swapchain->QueryInterface(&swapchain3)))
	{
		const com_ptr<D3D12CommandQueue> &command_queue = reinterpret_cast<const com_ptr<D3D12CommandQueue> &>(device_proxy);

		DXGISwapChain *reshade_swapchain = new DXGISwapChain(factory, command_queue.get(), swapchain3.get());

		if (reshade_swapchain != nullptr)
		{
			reshade::log::message(reshade::log::level::debug, "Returning IDXGISwapChain%hu object %p (%p).", reshade_swapchain->_interface_version, reshade_swapchain, reshade_swapchain->_orig);
			return reshade_swapchain;
		}
	}
	else
	{
		reshade::log::message(reshade::log::level::warning, "Skipping swap chain because it is missing support for the IDXGISwapChain3 interface.");
	}

	return nullptr;
}
