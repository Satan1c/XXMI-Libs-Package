#pragma once

#include <d3d11_1.h>

#include "../globals.h"

namespace xxmi::d3d11 {

// The buffer a resource is, when its bind flags select it for the resource data cache; null for anything else.
inline ID3D11Resource *CachedBufferOf(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dim;
	resource->GetType(&dim);
	if (dim != D3D11_RESOURCE_DIMENSION_BUFFER)
		return nullptr;

	D3D11_BUFFER_DESC desc;
	static_cast<ID3D11Buffer *>(resource)->GetDesc(&desc);

	return (desc.BindFlags & (D3D11_BIND_FLAG)G->resources.cache_resource_data) ? resource : nullptr;
}

// The pointer outlives the reference taken to read it: the view holds one for as long as it lives.
inline ID3D11Resource *CachedBufferOf(ID3D11View *view)
{
	ID3D11Resource *resource = nullptr;
	view->GetResource(&resource);
	if (!resource)
		return nullptr;

	ID3D11Resource *buffer = CachedBufferOf(resource);
	resource->Release();
	return buffer;
}

} // namespace xxmi::d3d11
