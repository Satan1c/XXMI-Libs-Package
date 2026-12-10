#pragma once

struct IUnknown;
struct IDXGIFactory;
struct IDXGISwapChain;
class DXGISwapChain;

template <typename T>
class com_ptr;

bool TryUnwrapD3D12CommandQueue(IUnknown *&device, com_ptr<IUnknown> &device_proxy);
DXGISwapChain *CreateD3D12SwapChainProxy(IDXGIFactory *factory, const com_ptr<IUnknown> &device_proxy,
		IDXGISwapChain *swapchain);
