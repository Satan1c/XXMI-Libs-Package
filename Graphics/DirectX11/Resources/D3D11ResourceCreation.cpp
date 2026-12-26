#include <cassert>
#include <cstddef>

#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/Resources/ResourceHash.h"

static int get_resized_num_elements(ID3D11Resource *resource)
{
	EnterCriticalSectionPretty(&G->locks.mResourcesLock);
		const ResourceHandleInfo *handle_info = GetResourceHandleInfo(resource);
		const int num_elements = handle_info ? handle_info->resized_num_elements : -1;
	LeaveCriticalSection(&G->locks.mResourcesLock);

	return num_elements;
}

template <typename DescType, typename Create>
static HRESULT create_unordered_access_view(ID3D11Resource *pResource, const DescType *pDesc, const Create &create)
{
	if (pDesc) {
		const int resized_num_elements = get_resized_num_elements(pResource);

		if (resized_num_elements != -1) {
			const UINT num_elements = xxmi::resized_view_elements(resized_num_elements, pDesc->Buffer.FirstElement, pDesc->Buffer.NumElements);

			if (num_elements != pDesc->Buffer.NumElements) {
				DescType pNewDesc = *pDesc;
				pNewDesc.Buffer.NumElements = num_elements;
				//LogOverlayW(LOG_INFO, L"UAV resized: %d->%d\n", pDesc->Buffer.NumElements, resized_num_elements);
				return create(&pNewDesc);
			}
		}
	}

	return create(pDesc);
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateUnorderedAccessView(ID3D11Resource *pResource, const D3D11_UNORDERED_ACCESS_VIEW_DESC *pDesc, ID3D11UnorderedAccessView **ppUAView)
{
	return create_unordered_access_view(pResource, pDesc, [&](const D3D11_UNORDERED_ACCESS_VIEW_DESC *pNewDesc) {
		return _orig->CreateUnorderedAccessView(pResource, pNewDesc, ppUAView);
	});
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateUnorderedAccessView1(ID3D11Resource *pResource, const D3D11_UNORDERED_ACCESS_VIEW_DESC1 *pDesc1, ID3D11UnorderedAccessView1 **ppUAView1)
{
	assert(_interface_version >= 3);

	return create_unordered_access_view(pResource, pDesc1, [&](const D3D11_UNORDERED_ACCESS_VIEW_DESC1 *pNewDesc1) {
		return static_cast<ID3D11Device3*>(_orig)->CreateUnorderedAccessView1(pResource, pNewDesc1, ppUAView1);
	});
}

static bool check_texture_override_iteration(TextureOverride *textureOverride)
{
	if (textureOverride->iterations.empty())
		return true;

	std::vector<int>::iterator k = textureOverride->iterations.begin();
	const int currentIteration = textureOverride->iterations[0] = textureOverride->iterations[0] + 1;
	LogInfo("  current iteration = %d\n", currentIteration);

	while (++k != textureOverride->iterations.end()) {
		if (currentIteration == *k)
			return true;
	}

	LogInfo("  override skipped\n");
	return false;
}

// Template specialisations to override resource descriptions.
// TODO: Refactor this to use common code with CustomResource.
// TODO: Add overrides for BindFlags since they can affect the stereo mode.
// Maybe MiscFlags as well in case we need to do something like forcing a buffer to be unstructured to allow it to be steroised when StereoFlagsDX10=0x000C000.

template <typename DescType>
static void override_resource_desc_common_2d_3d(DescType *desc, TextureOverride *textureOverride)
{
	if (textureOverride->format != -1) {
		LogInfo("  setting custom format to %d\n", textureOverride->format);
		desc->Format = static_cast<DXGI_FORMAT>(textureOverride->format);
	}

	if (textureOverride->width != -1) {
		LogInfo("  setting custom width to %d\n", textureOverride->width);
		desc->Width = textureOverride->width;
	}

	if (textureOverride->width_multiply != 1.0f) {
		desc->Width = static_cast<UINT>(desc->Width * textureOverride->width_multiply);
		LogInfo("  multiplying custom width by %f to %d\n", textureOverride->width_multiply, desc->Width);
	}

	if (textureOverride->height != -1) {
		LogInfo("  setting custom height to %d\n", textureOverride->height);
		desc->Height = textureOverride->height;
	}

	if (textureOverride->height_multiply != 1.0f) {
		desc->Height = static_cast<UINT>(desc->Height * textureOverride->height_multiply);
		LogInfo("  multiplying custom height by %f to %d\n", textureOverride->height_multiply, desc->Height);
	}
}

static void override_resource_desc(D3D11_BUFFER_DESC *desc, const TextureOverride *textureOverride) {
	if (textureOverride->override_byte_width != -1) {
		if (desc->ByteWidth < static_cast<UINT>(textureOverride->override_byte_width)) {
			LogInfo("  resizing buffer: %d->%d\n", desc->ByteWidth, textureOverride->override_byte_width);
			//LogOverlayW(LOG_WARNING, L"Buffer resized: %d->%d\n - [%s]\n", desc->ByteWidth, textureOverride->override_byte_width, textureOverride->ini_section.c_str());
			desc->ByteWidth = textureOverride->override_byte_width;
		}
	}
}
static void override_resource_desc(const D3D11_TEXTURE1D_DESC *desc, const TextureOverride *textureOverride) {}
static void override_resource_desc(D3D11_TEXTURE2D_DESC *desc, TextureOverride *textureOverride)
{
	override_resource_desc_common_2d_3d(desc, textureOverride);
}
static void override_resource_desc(D3D11_TEXTURE3D_DESC *desc, TextureOverride *textureOverride)
{
	override_resource_desc_common_2d_3d(desc, textureOverride);
}

template <typename DescType>
static const DescType* process_texture_override(uint32_t hash,
		const DescType *origDesc,
		DescType *newDesc,
		int *applied_num_elements = nullptr)
{
	TextureOverrideMatches matches;
	TextureOverride *textureOverride = nullptr;
	const DescType* ret = origDesc;
	unsigned i;

	find_texture_overrides(hash, origDesc, &matches, nullptr);

	if (origDesc && !matches.empty()) {
		// There is at least one matching texture override,
		// which means we may possibly be altering the resource description.
		// Make a copy of it and adjust the return pointer to the copy:
		*newDesc = *origDesc;
		ret = newDesc;

		// We go through each matching texture override applying any resource description and stereo mode overrides.
		// The texture overrides with higher priorities come later in the list,
		// so if there are any conflicts they will override the earlier lower priority ones.
		for (i = 0; i < matches.size(); i++) {
			textureOverride = matches[i];

			if (LogFile) {
				char buf[256];
				StrResourceDesc(buf, 256, origDesc);
				LogInfo("  %S matched resource with hash=%08x %s\n",
						textureOverride->ini_section.c_str(), hash, buf);
			}

			if (!check_texture_override_iteration(textureOverride))
				continue;
			override_resource_desc(newDesc, textureOverride);

			if (applied_num_elements)
				*applied_num_elements = (std::max)(*applied_num_elements, textureOverride->override_num_elements);
		}
	}

	return ret;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateBuffer(const D3D11_BUFFER_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Buffer **ppBuffer)
{
	D3D11_BUFFER_DESC newDesc;
	const D3D11_BUFFER_DESC *pNewDesc = nullptr;

	LogDebug("D3D11Device::CreateBuffer called\n");
	if (pDesc)
		LogDebugResourceDesc(pDesc);

	// Create hash from the raw buffer data if available,
	// but also include the pDesc data as a unique fingerprint for a buffer.
	uint32_t data_hash = 0, hash = 0;
	if (pInitialData && pInitialData->pSysMem && pDesc)
		hash = data_hash = crc32c_hw(hash, pInitialData->pSysMem, pDesc->ByteWidth);
	if (pDesc)
		hash = crc32c_hw(hash, pDesc, sizeof(D3D11_BUFFER_DESC));

	// Override custom settings?
	int num_elements = -1;
	pNewDesc = process_texture_override(hash, pDesc, &newDesc, &num_elements);

	LockResourceCreationMode();
	const HRESULT hr = _orig->CreateBuffer(pNewDesc, pInitialData, ppBuffer);
	UnlockResourceCreationMode();

	if (hr == S_OK && ppBuffer && *ppBuffer)
	{
		EnterCriticalSectionPretty(&G->locks.mResourcesLock);
			ResourceHandleInfo *handle_info = &G->resources_d3d11.mResources[*ppBuffer];
			new ResourceReleaseTracker(*ppBuffer);
			handle_info->type = D3D11_RESOURCE_DIMENSION_BUFFER;
			handle_info->hash = hash;
			handle_info->orig_hash = hash;
			handle_info->data_hash = data_hash;
			if (pDesc && pNewDesc->ByteWidth != pDesc->ByteWidth)
				handle_info->resized_num_elements = num_elements;

			// The data hash is only used for hash tracking below
		LeaveCriticalSection(&G->locks.mResourcesLock);
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			// For stat collection and hash contamination tracking:
			if (G->hunting.hunting && pDesc) {
				G->resources_d3d11.mResourceInfo[hash] = *pDesc;
				G->resources_d3d11.mResourceInfo[hash].initial_data_used_in_hash = !!data_hash;
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateTexture1D(const D3D11_TEXTURE1D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture1D **ppTexture1D)
{
	D3D11_TEXTURE1D_DESC newDesc;
	const D3D11_TEXTURE1D_DESC *pNewDesc = nullptr;
	uint32_t data_hash, hash;

	LogDebug("D3D11Device::CreateTexture1D called\n");
	if (pDesc)
		LogDebugResourceDesc(pDesc);

	hash = data_hash = CalcTexture1DDataHash(pDesc, pInitialData);
	if (pDesc)
		hash = crc32c_hw(hash, pDesc, sizeof(D3D11_TEXTURE1D_DESC));
	LogDebug("  InitialData = %p, hash = %08lx\n", pInitialData, hash);

	// Override custom settings?
	pNewDesc = process_texture_override(hash, pDesc, &newDesc);

	LockResourceCreationMode();
	const HRESULT hr = _orig->CreateTexture1D(pNewDesc, pInitialData, ppTexture1D);
	UnlockResourceCreationMode();

	if (hr == S_OK && ppTexture1D && *ppTexture1D)
	{
		EnterCriticalSectionPretty(&G->locks.mResourcesLock);
			ResourceHandleInfo *handle_info = &G->resources_d3d11.mResources[*ppTexture1D];
			new ResourceReleaseTracker(*ppTexture1D);
			handle_info->type = D3D11_RESOURCE_DIMENSION_TEXTURE1D;
			handle_info->hash = hash;
			handle_info->orig_hash = hash;
			handle_info->data_hash = data_hash;

		LeaveCriticalSection(&G->locks.mResourcesLock);
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);

			// For stat collection and hash contamination tracking:
			if (G->hunting.hunting && pDesc) {
				G->resources_d3d11.mResourceInfo[hash] = *pDesc;
				G->resources_d3d11.mResourceInfo[hash].initial_data_used_in_hash = !!data_hash;
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
	return hr;
}

static bool heuristic_could_be_possible_resolution(unsigned width, unsigned height)
{
	// Exclude very small resolutions:
	if (width < 640 || height < 480)
		return false;

	// Assume square textures are not a resolution, like 3D Vision:
	if (width == height)
		return false;

	// Special case for WATCH_DOGS2 1.09.154 update,
	// which creates 16384 x 4096 shadow maps on ultra that are mistaken for the resolution.
	// I don't think that 4 is ever a valid aspect radio, so exclude it:
	if (width == height * 4)
		return false;

	return true;
}

// The DESC1 structures only append TextureLayout to the older ones.
// Hashing and overriding the older part gives a texture the same hash and overrides through either call.
template <typename DescType, typename Desc1Type>
static DescType get_base_desc(const Desc1Type &desc1)
{
	static_assert(offsetof(Desc1Type, TextureLayout) == sizeof(DescType));

	DescType desc;
	memcpy(&desc, &desc1, sizeof(desc));

	return desc;
}

template <typename Desc1Type, typename DescType>
static Desc1Type replace_base_desc(Desc1Type desc1, const DescType &desc)
{
	static_assert(offsetof(Desc1Type, TextureLayout) == sizeof(DescType));

	memcpy(&desc1, &desc, sizeof(desc));

	return desc1;
}

template <typename Create>
static HRESULT create_tracked_texture_2d(const D3D11_TEXTURE2D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture2D **ppTexture2D, const Create &create)
{
	D3D11_TEXTURE2D_DESC newDesc;
	const D3D11_TEXTURE2D_DESC *pNewDesc = nullptr;

	LogDebug("D3D11Device::CreateTexture2D called with parameters\n");
	if (pDesc)
		LogDebugResourceDesc(pDesc);
	if (pInitialData && pInitialData->pSysMem)
	{
		LogDebugNoNL("  pInitialData = %p->%p, SysMemPitch: %u, SysMemSlicePitch: %u ",
			pInitialData, pInitialData->pSysMem, pInitialData->SysMemPitch, pInitialData->SysMemSlicePitch);
		const uint8_t* hex = static_cast<const uint8_t*>(pInitialData->pSysMem);
		for (size_t i = 0; i < 16; i++)
			LogDebugNoNL(" %02hX", hex[i]);
		LogDebug("\n");
	}

	// Rectangular depth stencil textures of at least 640x480 may indicate the game's resolution,
	// for games that upscale to their swap chains:
	if (pDesc &&
		(pDesc->BindFlags & D3D11_BIND_DEPTH_STENCIL) &&
		G->runtime.mResolutionInfo.from == GetResolutionFrom::DEPTH_STENCIL &&
		heuristic_could_be_possible_resolution(pDesc->Width, pDesc->Height))
	{
		G->runtime.mResolutionInfo.width = pDesc->Width;
		G->runtime.mResolutionInfo.height = pDesc->Height;
		LogInfo("Got resolution from depth/stencil buffer: %ix%i\n",
			G->runtime.mResolutionInfo.width, G->runtime.mResolutionInfo.height);
	}

	// Hash based on raw texture data
	//
	// TODO: Wrap these texture objects and return them to the game.
	//  That would avoid the hash lookup later.

	// We are using both pDesc and pInitialData if it exists.  Even in the
	// pInitialData=0 case, we still need to make a hash,
	// as these are often hashes that are created on the fly, filled in later.
	// So, even though all we have to go on is the easily duplicated pDesc,
	// we'll still use it and accept that we might get collisions.

	// Also, we see duplicate hashes happen, sort-of collisions.  These don't
	// happen because of hash miscalculation, they are literally exactly the same data.
	// Like a fully black texture screen size, shows up multiple times and calculates to same hash.
	// We also see the handle itself get reused.
	// That suggests that maybe we ought to be tracking Release operations as well,
	// and removing them from the map.

	uint32_t data_hash, hash;
	hash = data_hash = CalcTexture2DDataHash(pDesc, pInitialData);
	if (pDesc)
		hash = CalcTexture2DDescHash(hash, pDesc);
	LogDebug("  InitialData = %p, hash = %08lx\n", pInitialData, hash);

	// Override custom settings?
	pNewDesc = process_texture_override(hash, pDesc, &newDesc);

	// Actual creation:
	LockResourceCreationMode();
	const HRESULT hr = create(pNewDesc);
	UnlockResourceCreationMode();

	if (ppTexture2D) LogDebug("  returns result = %x, handle = %p\n", hr, *ppTexture2D);

	// Register texture. Every one seen.
	if (hr == S_OK && ppTexture2D)
	{
		D3D11_TEXTURE2D_DESC actualDesc = {};
		(*ppTexture2D)->GetDesc(&actualDesc);

		EnterCriticalSectionPretty(&G->locks.mResourcesLock);
			ResourceHandleInfo *handle_info = &G->resources_d3d11.mResources[*ppTexture2D];
			new ResourceReleaseTracker(*ppTexture2D);
			handle_info->type = D3D11_RESOURCE_DIMENSION_TEXTURE2D;
			handle_info->hash = hash;
			handle_info->orig_hash = hash;
			handle_info->data_hash = data_hash;
			handle_info->InitializeSubresourceTracking(actualDesc.MipLevels, actualDesc.ArraySize, pInitialData != nullptr);
			if (pDesc)
				memcpy(&handle_info->desc2D, pDesc, sizeof(D3D11_TEXTURE2D_DESC));
		LeaveCriticalSection(&G->locks.mResourcesLock);

		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			if (G->hunting.hunting && pDesc) {
				G->resources_d3d11.mResourceInfo[hash] = *pDesc;
				G->resources_d3d11.mResourceInfo[hash].initial_data_used_in_hash = !!data_hash;
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateTexture2D(const D3D11_TEXTURE2D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture2D **ppTexture2D)
{
	return create_tracked_texture_2d(pDesc, pInitialData, ppTexture2D, [&](const D3D11_TEXTURE2D_DESC *pNewDesc) {
		return _orig->CreateTexture2D(pNewDesc, pInitialData, ppTexture2D);
	});
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateTexture2D1(const D3D11_TEXTURE2D_DESC1 *pDesc1, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture2D1 **ppTexture2D)
{
	assert(_interface_version >= 3);
	ID3D11Device3* const device3 = static_cast<ID3D11Device3*>(_orig);

	if (!pDesc1)
		return device3->CreateTexture2D1(pDesc1, pInitialData, ppTexture2D);

	const D3D11_TEXTURE2D_DESC desc = get_base_desc<D3D11_TEXTURE2D_DESC>(*pDesc1);

	return create_tracked_texture_2d(&desc, pInitialData, reinterpret_cast<ID3D11Texture2D**>(ppTexture2D), [&](const D3D11_TEXTURE2D_DESC *pNewDesc) {
		const D3D11_TEXTURE2D_DESC1 newDesc1 = replace_base_desc(*pDesc1, *pNewDesc);
		return device3->CreateTexture2D1(&newDesc1, pInitialData, ppTexture2D);
	});
}

template <typename Create>
static HRESULT create_tracked_texture_3d(const D3D11_TEXTURE3D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture3D **ppTexture3D, const Create &create)
{
	D3D11_TEXTURE3D_DESC newDesc;
	const D3D11_TEXTURE3D_DESC *pNewDesc = nullptr;

	LogDebug("D3D11Device::CreateTexture3D called with parameters\n");
	if (pDesc)
		LogDebugResourceDesc(pDesc);
	if (pInitialData && pInitialData->pSysMem) {
		LogDebug("  pInitialData = %p->%p, SysMemPitch: %u, SysMemSlicePitch: %u\n",
			pInitialData, pInitialData->pSysMem, pInitialData->SysMemPitch, pInitialData->SysMemSlicePitch);
	}

	// Rectangular depth stencil textures of at least 640x480 may indicate the game's resolution,
	// for games that upscale to their swap chains:
	if (pDesc && (pDesc->BindFlags & D3D11_BIND_DEPTH_STENCIL) &&
		G->runtime.mResolutionInfo.from == GetResolutionFrom::DEPTH_STENCIL &&
		heuristic_could_be_possible_resolution(pDesc->Width, pDesc->Height)) {
		G->runtime.mResolutionInfo.width = pDesc->Width;
		G->runtime.mResolutionInfo.height = pDesc->Height;
		LogInfo("Got resolution from depth/stencil buffer: %ix%i\n",
			G->runtime.mResolutionInfo.width, G->runtime.mResolutionInfo.height);
	}

	// Create hash code from raw texture data and description.
	// Initial data is optional, so we might have zero data to add to the hash there.
	uint32_t data_hash, hash;
	hash = data_hash = CalcTexture3DDataHash(pDesc, pInitialData);
	if (pDesc)
		hash = CalcTexture3DDescHash(hash, pDesc);
	LogDebug("  InitialData = %p, hash = %08lx\n", pInitialData, hash);

	// Override custom settings?
	pNewDesc = process_texture_override(hash, pDesc, &newDesc);

	LockResourceCreationMode();
	const HRESULT hr = create(pNewDesc);
	UnlockResourceCreationMode();

	// Register texture.
	if (hr == S_OK && ppTexture3D)
	{
		EnterCriticalSectionPretty(&G->locks.mResourcesLock);
			ResourceHandleInfo *handle_info = &G->resources_d3d11.mResources[*ppTexture3D];
			new ResourceReleaseTracker(*ppTexture3D);
			handle_info->type = D3D11_RESOURCE_DIMENSION_TEXTURE3D;
			handle_info->hash = hash;
			handle_info->orig_hash = hash;
			handle_info->data_hash = data_hash;
			if (pDesc)
				memcpy(&handle_info->desc3D, pDesc, sizeof(D3D11_TEXTURE3D_DESC));
		LeaveCriticalSection(&G->locks.mResourcesLock);
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			if (G->hunting.hunting && pDesc) {
				G->resources_d3d11.mResourceInfo[hash] = *pDesc;
				G->resources_d3d11.mResourceInfo[hash].initial_data_used_in_hash = !!data_hash;
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	LogDebug("  returns result = %x\n", hr);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateTexture3D(const D3D11_TEXTURE3D_DESC *pDesc, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture3D **ppTexture3D)
{
	return create_tracked_texture_3d(pDesc, pInitialData, ppTexture3D, [&](const D3D11_TEXTURE3D_DESC *pNewDesc) {
		return _orig->CreateTexture3D(pNewDesc, pInitialData, ppTexture3D);
	});
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateTexture3D1(const D3D11_TEXTURE3D_DESC1 *pDesc1, const D3D11_SUBRESOURCE_DATA *pInitialData, ID3D11Texture3D1 **ppTexture3D)
{
	assert(_interface_version >= 3);
	ID3D11Device3* const device3 = static_cast<ID3D11Device3*>(_orig);

	if (!pDesc1)
		return device3->CreateTexture3D1(pDesc1, pInitialData, ppTexture3D);

	const D3D11_TEXTURE3D_DESC desc = get_base_desc<D3D11_TEXTURE3D_DESC>(*pDesc1);

	return create_tracked_texture_3d(&desc, pInitialData, reinterpret_cast<ID3D11Texture3D**>(ppTexture3D), [&](const D3D11_TEXTURE3D_DESC *pNewDesc) {
		const D3D11_TEXTURE3D_DESC1 newDesc1 = replace_base_desc(*pDesc1, *pNewDesc);
		return device3->CreateTexture3D1(&newDesc1, pInitialData, ppTexture3D);
	});
}

void xxmi::d3d11::D3D11Device::RecordZBufferView(ID3D11Resource *pResource, ID3D11ShaderResourceView *pSRView)
{
	// Check for depth buffer view.
	if (G->resources.ZBufferHashToInject)
	{
		EnterCriticalSectionPretty(&G->locks.mResourcesLock);
		const unordered_map<ID3D11Resource *, ResourceHandleInfo>::iterator i = lookup_resource_handle_info(pResource);
		if (i != G->resources_d3d11.mResources.end() && i->second.hash == G->resources.ZBufferHashToInject)
		{
			LogInfo("  resource view of z buffer found: handle = %p, hash = %08lx\n", pSRView, i->second.hash);

			mZBufferResourceView = pSRView;
		}
		LeaveCriticalSection(&G->locks.mResourcesLock);
	}
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateShaderResourceView(ID3D11Resource *pResource, const D3D11_SHADER_RESOURCE_VIEW_DESC *pDesc, ID3D11ShaderResourceView **ppSRView)
{
	LogDebug("D3D11Device::CreateShaderResourceView called\n");

	const HRESULT hr = _orig->CreateShaderResourceView(pResource, pDesc, ppSRView);

	if (hr == S_OK && ppSRView)
		RecordZBufferView(pResource, *ppSRView);

	LogDebug("  returns result = %x\n", hr);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateShaderResourceView1(ID3D11Resource *pResource, const D3D11_SHADER_RESOURCE_VIEW_DESC1 *pDesc1, ID3D11ShaderResourceView1 **ppSRView1)
{
	LogDebug("D3D11Device::CreateShaderResourceView1 called\n");
	assert(_interface_version >= 3);

	const HRESULT hr = static_cast<ID3D11Device3*>(_orig)->CreateShaderResourceView1(pResource, pDesc1, ppSRView1);

	if (hr == S_OK && ppSRView1)
		RecordZBufferView(pResource, *ppSRView1);

	LogDebug("  returns result = %x\n", hr);

	return hr;
}
