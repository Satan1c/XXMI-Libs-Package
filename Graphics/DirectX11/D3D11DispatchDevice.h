#pragma once

#include "D3D11Objects.h"

namespace xxmi::d3d11 {

// The device whose Present is dispatching input and overrides.
// The Core listeners and override logic carry no device,
// so the DX11 code they call back into reads it from here.
// Scopes nest, and are per thread like the Present that opens them.
class DispatchDeviceScope {
public:
	explicit DispatchDeviceScope(D3D11Device *device) :
		previous(current)
	{
		current = device;
	}

	~DispatchDeviceScope()
	{
		current = previous;
	}

	DispatchDeviceScope(const DispatchDeviceScope &) = delete;
	DispatchDeviceScope &operator=(const DispatchDeviceScope &) = delete;

	static D3D11Device *Current()
	{
		return current;
	}

private:
	D3D11Device *previous;
	static inline thread_local D3D11Device *current = nullptr;
};

// Callers only run while a device is dispatching them;
// without one there is nothing to run on, so fail loudly instead of dereferencing null.
D3D11Device *RequireDispatchDevice(const char *caller);

}
