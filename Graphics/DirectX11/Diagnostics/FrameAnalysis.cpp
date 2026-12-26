#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Diagnostics/FrameAnalysis.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Input/input.h"
#include <ScreenGrab.h>
#include <wincodec.h>
#include <Strsafe.h>
#include <stdarg.h>
#include <Shlwapi.h>
#include <locale>
// For windows shortcuts:
#include <shobjidl.h>
#include <shlguid.h>
#include <stdexcept>
#include <DirectXTex.h>

// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:








FrameAnalysisContext::FrameAnalysisContext(ID3D11Device1 *pDevice, ID3D11DeviceContext1 *pContext) :
	xxmi::d3d11::D3D11Context(pDevice, pContext)
{
	analyse_options = FrameAnalysisOptions::INVALID;
	oneshot_analyse_options = FrameAnalysisOptions::INVALID;
	oneshot_valid = false;
	frame_analysis_log = nullptr;
	draw_call = 0;
	draw_call_frame_no = 0;
	non_draw_call_dump_counter = 0;
}

FrameAnalysisContext::~FrameAnalysisContext()
{
	if (frame_analysis_log)
		fclose(frame_analysis_log);
}

// For calls other than a draw: they obey a one-shot trigger, but leave it for the next draw to consume.
FrameAnalysisOptions FrameAnalysisContext::GetPendingAnalyseOptions() const
{
	FrameAnalysisOptions options = G->analysis.cur_analyse_options;

	if (oneshot_valid)
		options |= oneshot_analyse_options;

	return options;
}

void FrameAnalysisContext::FrameAnalysisClearRT(ID3D11RenderTargetView *target)
{
	FLOAT colour[4] = {0,0,0,0};
	ID3D11Resource *resource = nullptr;

	// FIXME: Do this before each draw call instead of when render targets are assigned to fix assigned render targets not being cleared,
	// and work better with frame analysis triggers

	if (!(GetPendingAnalyseOptions() & FrameAnalysisOptions::CLEAR_RT))
		return;

	// Use the address of the resource rather than the view to determine if we have seen it before,
	// so we don't clear a render target that is simply used as several different types of views:
	target->GetResource(&resource);
	if (!resource)
		return;
	resource->Release(); // Don't need the object, only the address

	if (G->analysis.frame_analysis_seen_rts.count(resource))
		return;
	G->analysis.frame_analysis_seen_rts.insert(resource);

	GetPassThroughOrigContext1()->ClearRenderTargetView(target, colour);
}

void FrameAnalysisContext::FrameAnalysisClearUAV(ID3D11UnorderedAccessView *uav)
{
	UINT values[4] = {0,0,0,0};
	ID3D11Resource *resource = nullptr;

	// FIXME: Do this before each draw/dispatch call instead of when UAVs are assigned to fix assigned render targets not being cleared,
	// and work better with frame analysis triggers

	if (!(GetPendingAnalyseOptions() & FrameAnalysisOptions::CLEAR_RT))
		return;

	// Use the address of the resource rather than the view to determine if we have seen it before,
	// so we don't clear a render target that is simply used as several different types of views:
	uav->GetResource(&resource);
	if (!resource)
		return;
	resource->Release(); // Don't need the object, only the address

	if (G->analysis.frame_analysis_seen_rts.count(resource))
		return;
	G->analysis.frame_analysis_seen_rts.insert(resource);

	GetPassThroughOrigContext1()->ClearUnorderedAccessViewUint(uav, values);
}

void FrameAnalysisContext::FrameAnalysisTrigger(FrameAnalysisOptions new_options)
{
	if (new_options & FrameAnalysisOptions::PERSIST) {
		G->analysis.cur_analyse_options = new_options;
	} else {
		if (oneshot_valid)
			oneshot_analyse_options |= new_options;
		else
			oneshot_analyse_options = new_options;
		oneshot_valid = true;
	}
}

void FrameAnalysisContext::update_per_draw_analyse_options()
{
	analyse_options = G->analysis.cur_analyse_options;

	// Log whenever new persistent options take effect, but only once:
	if (G->analysis.cur_analyse_options & FrameAnalysisOptions::PERSIST) {
		FALogInfo(L"analyse_options (persistent): %08x\n", G->analysis.cur_analyse_options);
		G->analysis.cur_analyse_options &= static_cast<FrameAnalysisOptions>(~FrameAnalysisOptions::PERSIST);
	}

	if (!oneshot_valid)
		return;

	FALogInfo(L"analyse_options (one-shot): %08x\n", oneshot_analyse_options);

	analyse_options = oneshot_analyse_options;
	oneshot_analyse_options = FrameAnalysisOptions::INVALID;
	oneshot_valid = false;
}

void FrameAnalysisContext::set_default_dump_formats(bool draw)
{
	// Textures: default to .jps when possible, .bin otherwise:
	if (!(analyse_options & FrameAnalysisOptions::FMT_2D_MASK))
		analyse_options |= FrameAnalysisOptions::FMT_2D_AUTO;

	if (!(analyse_options & FrameAnalysisOptions::FMT_BUF_MASK)) {
		if (draw) {
			// If we are dumping specific buffer binds slots default to txt,
			// otherwise buffers aren't dumped by default:
			if (analyse_options & FrameAnalysisOptions::DUMP_XB_MASK)
				analyse_options |= FrameAnalysisOptions::FMT_BUF_TXT;
		} else {
			// Command list dump, or dump_on_update/unmap - we always want to dump both textures and buffers.
			// For buffers we default to both binary and text for now:
			analyse_options |= FrameAnalysisOptions::FMT_BUF_TXT;
			analyse_options |= FrameAnalysisOptions::FMT_BUF_BIN;
		}
	}
}

void FrameAnalysisContext::FrameAnalysisAfterDraw(bool compute, DrawCallInfo *call_info)
{
	update_per_draw_analyse_options();

	// Update: We now have an option to allow analysis on deferred contexts,
	// because it can still be useful to dump some types of resources in these cases.
	// Render and depth targets will be pretty useless, and their use in texture slots will be similarly useless,
	// but textures that come from the CPU, constant buffers, vertex buffers,
	// etc that aren't changed on the GPU can still be useful.
	//
	// Later we might want to think about ways  we could analyse render
	// targets & UAVs in deferred contexts - a simple approach would be to dump out the back buffer after executing a command list in the immediate context,
	// however this would only show the combined result of all the draw calls from the deferred context,
	// and not the results of the individual draw operations.
	//
	// Another more in-depth approach would be to create the stereo resources now and issue the reverse blits,
	// then dump them all after executing the command list.
	// Note that the NVAPI call is not per-context and therefore may have threading issues,
	// and it's not clear if it would have to be enabled while submitting the copy commands in the deferred context,
	// or while playing the command queue in the immediate context, or both.
	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_MASK) &&
	   (GetPassThroughOrigContext1()->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) {
		draw_call++;
		return;
	}

	analyse_options &= static_cast<FrameAnalysisOptions>(~FrameAnalysisOptions::STEREO_MASK);
	analyse_options |= FrameAnalysisOptions::MONO;

	set_default_dump_formats(true);

	// Grab the critical section now as we may need it several times during dumping for mResources
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	setlocale(LC_CTYPE, "en_US.UTF-8");

	if (analyse_options & FrameAnalysisOptions::DUMP_CB)
		DumpCBs(compute);

	if (!compute)
		DumpMesh(call_info);

	if (analyse_options & FrameAnalysisOptions::DUMP_SRV)
		DumpTextures(compute);

	if (analyse_options & FrameAnalysisOptions::DUMP_RT) {
		if (!compute)
			DumpRenderTargets();

		// UAVs can be used by both pixel shaders and compute shaders:
		DumpUAVs(compute);
	}

	if (analyse_options & FrameAnalysisOptions::DUMP_DEPTH && !compute)
		DumpDepthStencilTargets();

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	LeaveCriticalSection(&G->locks.mCriticalSection);

	draw_call++;
}

void FrameAnalysisContext::_FrameAnalysisAfterUpdate(ID3D11Resource *resource,
		FrameAnalysisOptions type_mask, const wchar_t *type)
{
	wchar_t filename[MAX_PATH];
	HRESULT hr;

	analyse_options = GetPendingAnalyseOptions();

	if (!(analyse_options & type_mask))
		return;

	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_MASK) &&
	   (GetPassThroughOrigContext1()->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) {
		FALogInfo(L"WARNING: dump_on_%ls used on deferred context, but no deferred_ctx options enabled\n", type);
		non_draw_call_dump_counter++;
		return;
	}

	// Don't bother trying to dump as stereo - Map/Unmap/Update are inherently mono
	analyse_options &= static_cast<FrameAnalysisOptions>(~FrameAnalysisOptions::STEREO_MASK);
	analyse_options |= FrameAnalysisOptions::MONO;

	set_default_dump_formats(false);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// We don't have a view at this point to get a fully typed format, so we leave format as DXGI_FORMAT_UNKNOWN,
	// which will use the format from the resource description.

	hr = FrameAnalysisFilenameResource(filename, MAX_PATH, type, resource, true);
	if (SUCCEEDED(hr)) {
		DumpResource(resource, filename, analyse_options, -1, DXGI_FORMAT_UNKNOWN, 0, 0);
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);

	non_draw_call_dump_counter++;
}

void FrameAnalysisContext::FrameAnalysisAfterUnmap(ID3D11Resource *resource)
{
	_FrameAnalysisAfterUpdate(resource, FrameAnalysisOptions::DUMP_ON_UNMAP, L"unmap");
}

void FrameAnalysisContext::FrameAnalysisAfterUpdate(ID3D11Resource *resource)
{
	_FrameAnalysisAfterUpdate(resource, FrameAnalysisOptions::DUMP_ON_UPDATE, L"update");
}

void FrameAnalysisContext::FrameAnalysisDump(ID3D11Resource *resource, FrameAnalysisOptions options,
		const wchar_t *target, DXGI_FORMAT format, UINT stride, UINT offset)
{
	wchar_t filename[MAX_PATH];
	HRESULT hr;

	analyse_options = options;

	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_MASK) &&
	   (GetPassThroughOrigContext1()->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) {
		// If the dump command is used, the user probably expects it to just work,
		// so turn on dumping from deferred contexts.
		// This generally should be fine since the dump command is only used for specific resources,
		// and so we are likely to be able to fit them all in memory.
		// We can't afford the same to analyse_options though.
		analyse_options |= FrameAnalysisOptions::DEFRD_CTX_DELAY;
	}

	analyse_options &= static_cast<FrameAnalysisOptions>(~FrameAnalysisOptions::STEREO_MASK);
	analyse_options |= FrameAnalysisOptions::MONO;

	set_default_dump_formats(false);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	setlocale(LC_CTYPE, "en_US.UTF-8");

	hr = FrameAnalysisFilenameResource(filename, MAX_PATH, target, resource, false);
	if (FAILED(hr)) {
		// If the ini section and resource name makes the filename too long, try again without them:
		hr = FrameAnalysisFilenameResource(filename, MAX_PATH, L"...", resource, false);
	}
	if (SUCCEEDED(hr))
		DumpResource(resource, filename, analyse_options, -1, format, stride, offset);

	setlocale(LC_CTYPE, G->config.gDefaultLocale.c_str());

	LeaveCriticalSection(&G->locks.mCriticalSection);

	non_draw_call_dump_counter++;
}

// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:








// -----------------------------------------------------------------------------------------------

ULONG STDMETHODCALLTYPE FrameAnalysisContext::AddRef(void)
{
	return xxmi::d3d11::D3D11Context::AddRef();
}

STDMETHODIMP_(ULONG) FrameAnalysisContext::Release(THIS)
{
	return xxmi::d3d11::D3D11Context::Release();
}

HRESULT STDMETHODCALLTYPE FrameAnalysisContext::QueryInterface(
		/* [in] */ REFIID riid,
		/* [iid_is][out] */ _COM_Outptr_ void __RPC_FAR *__RPC_FAR *ppvObject)
{
	if (ppvObject && IsEqualIID(riid, IID_FrameAnalysisContext)) {
		// This is a special case - only 3DMigoto itself should know this IID,
		// so this is us checking if it has a FrameAnalysisContext.
		// There's no need to call through to DX for this one.
		AddRef();
		*ppvObject = this;
		return S_OK;
	}

	return xxmi::d3d11::D3D11Context::QueryInterface(riid, ppvObject);
}

STDMETHODIMP_(void) FrameAnalysisContext::GetDevice(THIS_
		/* [annotation] */
		__out  ID3D11Device **ppDevice)
{
	return xxmi::d3d11::D3D11Context::GetDevice(ppDevice);
}

STDMETHODIMP FrameAnalysisContext::GetPrivateData(THIS_
		/* [annotation] */
		__in  REFGUID guid,
		/* [annotation] */
		__inout  UINT *pDataSize,
		/* [annotation] */
		__out_bcount_opt(*pDataSize)  void *pData)
{
	return xxmi::d3d11::D3D11Context::GetPrivateData(guid, pDataSize, pData);
}

STDMETHODIMP FrameAnalysisContext::SetPrivateData(THIS_
		/* [annotation] */
		__in  REFGUID guid,
		/* [annotation] */
		__in  UINT DataSize,
		/* [annotation] */
		__in_bcount_opt(DataSize)  const void *pData)
{
	return xxmi::d3d11::D3D11Context::SetPrivateData(guid, DataSize, pData);
}

STDMETHODIMP FrameAnalysisContext::SetPrivateDataInterface(THIS_
		/* [annotation] */
		__in  REFGUID guid,
		/* [annotation] */
		__in_opt  const IUnknown *pData)
{
	return xxmi::d3d11::D3D11Context::SetPrivateDataInterface(guid, pData);
}

STDMETHODIMP FrameAnalysisContext::Map(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pResource,
		/* [annotation] */
		__in  UINT Subresource,
		/* [annotation] */
		__in  D3D11_MAP MapType,
		/* [annotation] */
		__in  UINT MapFlags,
		/* [annotation] */
		__out D3D11_MAPPED_SUBRESOURCE *pMappedResource)
{
	FrameAnalysisLogNoNL("Map(pResource:0x%p, Subresource:%u, MapType:%u, MapFlags:%u, pMappedResource:0x%p)",
			pResource, Subresource, MapType, MapFlags, pMappedResource);
	FrameAnalysisLogResourceHash(pResource);

	return xxmi::d3d11::D3D11Context::Map(pResource, Subresource, MapType, MapFlags, pMappedResource);
}

STDMETHODIMP_(void) FrameAnalysisContext::Unmap(THIS_
		/* [annotation] */
		__in ID3D11Resource *pResource,
		/* [annotation] */
		__in  UINT Subresource)
{
	FrameAnalysisLogNoNL("Unmap(pResource:0x%p, Subresource:%u)",
			pResource, Subresource);
	FrameAnalysisLogResourceHash(pResource);

	xxmi::d3d11::D3D11Context::Unmap(pResource, Subresource);

	if (G->analysis.analyse_frame)
		FrameAnalysisAfterUnmap(pResource);
}

STDMETHODIMP_(void) FrameAnalysisContext::Begin(THIS_
		/* [annotation] */
		__in  ID3D11Asynchronous *pAsync)
{
	FrameAnalysisLogNoNL("Begin(pAsync:0x%p)", pAsync);
	FrameAnalysisLogAsyncQuery(pAsync);

	xxmi::d3d11::D3D11Context::Begin(pAsync);
}

STDMETHODIMP_(void) FrameAnalysisContext::End(THIS_
		/* [annotation] */
		__in  ID3D11Asynchronous *pAsync)
{
	FrameAnalysisLogNoNL("End(pAsync:0x%p)", pAsync);
	FrameAnalysisLogAsyncQuery(pAsync);

	xxmi::d3d11::D3D11Context::End(pAsync);
}

STDMETHODIMP FrameAnalysisContext::GetData(THIS_
		/* [annotation] */
		__in  ID3D11Asynchronous *pAsync,
		/* [annotation] */
		__out_bcount_opt(DataSize)  void *pData,
		/* [annotation] */
		__in  UINT DataSize,
		/* [annotation] */
		__in  UINT GetDataFlags)
{
	const HRESULT ret = xxmi::d3d11::D3D11Context::GetData(pAsync, pData, DataSize, GetDataFlags);

	FrameAnalysisLogNoNL("GetData(pAsync:0x%p, pData:0x%p, DataSize:%u, GetDataFlags:%u) = %u",
			pAsync, pData, DataSize, GetDataFlags, ret);
	FrameAnalysisLogAsyncQuery(pAsync);
	if (SUCCEEDED(ret))
		FrameAnalysisLogData(pData, DataSize);

	return ret;
}

STDMETHODIMP_(void) FrameAnalysisContext::SetPredication(THIS_
		/* [annotation] */
		__in_opt ID3D11Predicate *pPredicate,
		/* [annotation] */
		__in  BOOL PredicateValue)
{
	FrameAnalysisLogNoNL("SetPredication(pPredicate:0x%p, PredicateValue:%s)",
			pPredicate, PredicateValue ? "true" : "false");
	FrameAnalysisLogAsyncQuery(pPredicate);

	return xxmi::d3d11::D3D11Context::SetPredication(pPredicate, PredicateValue);
}

STDMETHODIMP_(void) FrameAnalysisContext::CopySubresourceRegion(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pDstResource,
		/* [annotation] */
		__in  UINT DstSubresource,
		/* [annotation] */
		__in  UINT DstX,
		/* [annotation] */
		__in  UINT DstY,
		/* [annotation] */
		__in  UINT DstZ,
		/* [annotation] */
		__in  ID3D11Resource *pSrcResource,
		/* [annotation] */
		__in  UINT SrcSubresource,
		/* [annotation] */
		__in_opt  const D3D11_BOX *pSrcBox)
{
	FrameAnalysisLog("CopySubresourceRegion(pDstResource:0x%p, DstSubresource:%u, DstX:%u, DstY:%u, DstZ:%u, pSrcResource:0x%p, SrcSubresource:%u, pSrcBox:0x%p)\n",
			pDstResource, DstSubresource, DstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox);
	FrameAnalysisLogResource(-1, "Src", pSrcResource);
	FrameAnalysisLogResource(-1, "Dst", pDstResource);

	xxmi::d3d11::D3D11Context::CopySubresourceRegion(pDstResource, DstSubresource, DstX, DstY, DstZ,
			pSrcResource, SrcSubresource, pSrcBox);
}

STDMETHODIMP_(void) FrameAnalysisContext::CopyResource(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pDstResource,
		/* [annotation] */
		__in  ID3D11Resource *pSrcResource)
{
	FrameAnalysisLog("CopyResource(pDstResource:0x%p, pSrcResource:0x%p)\n",
			pDstResource, pSrcResource);
	FrameAnalysisLogResource(-1, "Src", pSrcResource);
	FrameAnalysisLogResource(-1, "Dst", pDstResource);

	xxmi::d3d11::D3D11Context::CopyResource(pDstResource, pSrcResource);
}

STDMETHODIMP_(void) FrameAnalysisContext::UpdateSubresource(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pDstResource,
		/* [annotation] */
		__in  UINT DstSubresource,
		/* [annotation] */
		__in_opt  const D3D11_BOX *pDstBox,
		/* [annotation] */
		__in  const void *pSrcData,
		/* [annotation] */
		__in  UINT SrcRowPitch,
		/* [annotation] */
		__in  UINT SrcDepthPitch)
{
	FrameAnalysisLogNoNL("UpdateSubresource(pDstResource:0x%p, DstSubresource:%u, pDstBox:0x%p, pSrcData:0x%p, SrcRowPitch:%u, SrcDepthPitch:%u)",
			pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch);
	FrameAnalysisLogResourceHash(pDstResource);

	xxmi::d3d11::D3D11Context::UpdateSubresource(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch,
			SrcDepthPitch);

	if (G->analysis.analyse_frame)
		FrameAnalysisAfterUpdate(pDstResource);
}

STDMETHODIMP_(void) FrameAnalysisContext::CopyStructureCount(THIS_
		/* [annotation] */
		__in  ID3D11Buffer *pDstBuffer,
		/* [annotation] */
		__in  UINT DstAlignedByteOffset,
		/* [annotation] */
		__in  ID3D11UnorderedAccessView *pSrcView)
{
	FrameAnalysisLog("CopyStructureCount(pDstBuffer:0x%p, DstAlignedByteOffset:%u, pSrcView:0x%p)\n",
			pDstBuffer, DstAlignedByteOffset, pSrcView);
	FrameAnalysisLogView(-1, "Src", static_cast<ID3D11View*>(pSrcView));
	FrameAnalysisLogResource(-1, "Dst", pDstBuffer);

	xxmi::d3d11::D3D11Context::CopyStructureCount(pDstBuffer, DstAlignedByteOffset, pSrcView);
}

STDMETHODIMP_(void) FrameAnalysisContext::GenerateMips(THIS_
		/* [annotation] */
		__in  ID3D11ShaderResourceView *pShaderResourceView)
{
	FrameAnalysisLog("GenerateMips(pShaderResourceView:0x%p)\n",
			pShaderResourceView);
	FrameAnalysisLogView(-1, "", pShaderResourceView);

	xxmi::d3d11::D3D11Context::GenerateMips(pShaderResourceView);
}

STDMETHODIMP_(void) FrameAnalysisContext::SetResourceMinLOD(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pResource,
		FLOAT MinLOD)
{
	FrameAnalysisLogNoNL("SetResourceMinLOD(pResource:0x%p)",
			pResource);
	FrameAnalysisLogResourceHash(pResource);

	xxmi::d3d11::D3D11Context::SetResourceMinLOD(pResource, MinLOD);
}

STDMETHODIMP_(FLOAT) FrameAnalysisContext::GetResourceMinLOD(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pResource)
{
	const FLOAT ret = xxmi::d3d11::D3D11Context::GetResourceMinLOD(pResource);

	FrameAnalysisLogNoNL("GetResourceMinLOD(pResource:0x%p) = %f",
			pResource, ret);
	FrameAnalysisLogResourceHash(pResource);
	return ret;
}

STDMETHODIMP_(void) FrameAnalysisContext::ResolveSubresource(THIS_
		/* [annotation] */
		__in  ID3D11Resource *pDstResource,
		/* [annotation] */
		__in  UINT DstSubresource,
		/* [annotation] */
		__in  ID3D11Resource *pSrcResource,
		/* [annotation] */
		__in  UINT SrcSubresource,
		/* [annotation] */
		__in  DXGI_FORMAT Format)
{
	FrameAnalysisLog("ResolveSubresource(pDstResource:0x%p, DstSubresource:%u, pSrcResource:0x%p, SrcSubresource:%u, Format:%u)\n",
			pDstResource, DstSubresource, pSrcResource, SrcSubresource, Format);
	FrameAnalysisLogResource(-1, "Src", pSrcResource);
	FrameAnalysisLogResource(-1, "Dst", pDstResource);

	xxmi::d3d11::D3D11Context::ResolveSubresource(pDstResource, DstSubresource, pSrcResource, SrcSubresource, Format);
}

STDMETHODIMP_(void) FrameAnalysisContext::ExecuteCommandList(THIS_
		/* [annotation] */
		__in  ID3D11CommandList *pCommandList,
		BOOL RestoreContextState)
{
	FrameAnalysisLog("ExecuteCommandList(pCommandList:0x%p, RestoreContextState:%s)\n",
			pCommandList, RestoreContextState ? "true" : "false");

	xxmi::d3d11::D3D11Context::ExecuteCommandList(pCommandList, RestoreContextState);

	dump_deferred_resources(pCommandList);
}

STDMETHODIMP_(void) FrameAnalysisContext::GetPredication(THIS_
		/* [annotation] */
		__out_opt  ID3D11Predicate **ppPredicate,
		/* [annotation] */
		__out_opt  BOOL *pPredicateValue)
{
	xxmi::d3d11::D3D11Context::GetPredication(ppPredicate, pPredicateValue);

	FrameAnalysisLogNoNL("GetPredication(ppPredicate:0x%p, pPredicateValue:0x%p)",
			ppPredicate, pPredicateValue);
	FrameAnalysisLogAsyncQuery(ppPredicate ? *ppPredicate : nullptr);
}

STDMETHODIMP_(void) FrameAnalysisContext::ClearState(THIS)
{
	FrameAnalysisLog("ClearState()\n");

	xxmi::d3d11::D3D11Context::ClearState();
}

STDMETHODIMP_(void) FrameAnalysisContext::Flush(THIS)
{
	FrameAnalysisLog("Flush()\n");

	xxmi::d3d11::D3D11Context::Flush();
}

STDMETHODIMP_(D3D11_DEVICE_CONTEXT_TYPE) FrameAnalysisContext::GetType(THIS)
{
	const D3D11_DEVICE_CONTEXT_TYPE ret = xxmi::d3d11::D3D11Context::GetType();

	FrameAnalysisLog("GetType() = %u\n", ret);
	return ret;
}

STDMETHODIMP_(UINT) FrameAnalysisContext::GetContextFlags(THIS)
{
	const UINT ret = xxmi::d3d11::D3D11Context::GetContextFlags();

	FrameAnalysisLog("GetContextFlags() = %u\n", ret);
	return ret;
}

STDMETHODIMP FrameAnalysisContext::FinishCommandList(THIS_
		BOOL RestoreDeferredContextState,
		/* [annotation] */
		__out_opt  ID3D11CommandList **ppCommandList)
{
	const HRESULT ret = xxmi::d3d11::D3D11Context::FinishCommandList(RestoreDeferredContextState, ppCommandList);

	FrameAnalysisLog("FinishCommandList(ppCommandList:0x%p -> 0x%p) = %u\n", ppCommandList, ppCommandList ? *ppCommandList : nullptr, ret);

	if (ppCommandList)
		finish_deferred_resources(*ppCommandList);

	return ret;
}

void STDMETHODCALLTYPE FrameAnalysisContext::CopySubresourceRegion1(
		/* [annotation] */
		_In_  ID3D11Resource *pDstResource,
		/* [annotation] */
		_In_  UINT DstSubresource,
		/* [annotation] */
		_In_  UINT DstX,
		/* [annotation] */
		_In_  UINT DstY,
		/* [annotation] */
		_In_  UINT DstZ,
		/* [annotation] */
		_In_  ID3D11Resource *pSrcResource,
		/* [annotation] */
		_In_  UINT SrcSubresource,
		/* [annotation] */
		_In_opt_  const D3D11_BOX *pSrcBox,
		/* [annotation] */
		_In_  UINT CopyFlags)
{
	FrameAnalysisLog("CopySubresourceRegion1(pDstResource:0x%p, DstSubresource:%u, DstX:%u, DstY:%u, DstZ:%u, pSrcResource:0x%p, SrcSubresource:%u, pSrcBox:0x%p, CopyFlags:%u)\n",
			pDstResource, DstSubresource, DstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox, CopyFlags);
	FrameAnalysisLogResource(-1, "Src", pSrcResource);
	FrameAnalysisLogResource(-1, "Dst", pDstResource);

	xxmi::d3d11::D3D11Context::CopySubresourceRegion1(pDstResource, DstSubresource, DstX, DstY, DstZ, pSrcResource, SrcSubresource, pSrcBox, CopyFlags);
}

void STDMETHODCALLTYPE FrameAnalysisContext::UpdateSubresource1(
		/* [annotation] */
		_In_  ID3D11Resource *pDstResource,
		/* [annotation] */
		_In_  UINT DstSubresource,
		/* [annotation] */
		_In_opt_  const D3D11_BOX *pDstBox,
		/* [annotation] */
		_In_  const void *pSrcData,
		/* [annotation] */
		_In_  UINT SrcRowPitch,
		/* [annotation] */
		_In_  UINT SrcDepthPitch,
		/* [annotation] */
		_In_  UINT CopyFlags)
{
	FrameAnalysisLogNoNL("UpdateSubresource1(pDstResource:0x%p, DstSubresource:%u, pDstBox:0x%p, pSrcData:0x%p, SrcRowPitch:%u, SrcDepthPitch:%u, CopyFlags:%u)",
			pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch, CopyFlags);
	FrameAnalysisLogResourceHash(pDstResource);

	xxmi::d3d11::D3D11Context::UpdateSubresource1(pDstResource, DstSubresource, pDstBox, pSrcData, SrcRowPitch, SrcDepthPitch, CopyFlags);

	if (G->analysis.analyse_frame)
		FrameAnalysisAfterUpdate(pDstResource);
}

void STDMETHODCALLTYPE FrameAnalysisContext::DiscardResource(
		/* [annotation] */
		_In_  ID3D11Resource *pResource)
{
	FrameAnalysisLogNoNL("DiscardResource(pResource:0x%p)",
			pResource);
	FrameAnalysisLogResourceHash(pResource);

	xxmi::d3d11::D3D11Context::DiscardResource(pResource);
}

void STDMETHODCALLTYPE FrameAnalysisContext::DiscardView(
		/* [annotation] */
		_In_  ID3D11View *pResourceView)
{
	FrameAnalysisLog("DiscardView(pResourceView:0x%p)\n",
			pResourceView);
	FrameAnalysisLogView(-1, "", pResourceView);

	xxmi::d3d11::D3D11Context::DiscardView(pResourceView);
}

void STDMETHODCALLTYPE FrameAnalysisContext::SwapDeviceContextState(
		/* [annotation] */
		_In_  ID3DDeviceContextState *pState,
		/* [annotation] */
		_Out_opt_  ID3DDeviceContextState **ppPreviousState)
{
	FrameAnalysisLog("SwapDeviceContextState(pState:0x%p, ppPreviousState:0x%p)\n",
			pState, ppPreviousState);

	xxmi::d3d11::D3D11Context::SwapDeviceContextState(pState, ppPreviousState);
}

void STDMETHODCALLTYPE FrameAnalysisContext::DiscardView1(
		/* [annotation] */
		_In_  ID3D11View *pResourceView,
		/* [annotation] */
		_In_reads_opt_(NumRects)  const D3D11_RECT *pRects,
		UINT NumRects)
{
	FrameAnalysisLog("DiscardView1(pResourceView:0x%p, pRects:0x%p)\n",
			pResourceView, pRects);
	FrameAnalysisLogView(-1, "", pResourceView);

	xxmi::d3d11::D3D11Context::DiscardView1(pResourceView, pRects, NumRects);
}

// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:








STDMETHODIMP_(void) FrameAnalysisContext::Dispatch(THIS_
		/* [annotation] */
		__in  UINT ThreadGroupCountX,
		/* [annotation] */
		__in  UINT ThreadGroupCountY,
		/* [annotation] */
		__in  UINT ThreadGroupCountZ)
{
	FrameAnalysisLog("Dispatch(ThreadGroupCountX:%u, ThreadGroupCountY:%u, ThreadGroupCountZ:%u)\n",
			ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);

	xxmi::d3d11::D3D11Context::Dispatch(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);

	if (G->analysis.analyse_frame)
		FrameAnalysisAfterDraw(true, nullptr);
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DispatchIndirect(THIS_
		/* [annotation] */
		__in  ID3D11Buffer *pBufferForArgs,
		/* [annotation] */
		__in  UINT AlignedByteOffsetForArgs)
{
	FrameAnalysisLogNoNL("DispatchIndirect(pBufferForArgs:0x%p, AlignedByteOffsetForArgs:%u)",
			pBufferForArgs, AlignedByteOffsetForArgs);
	FrameAnalysisLogResourceHash(pBufferForArgs);

	xxmi::d3d11::D3D11Context::DispatchIndirect(pBufferForArgs, AlignedByteOffsetForArgs);

	if (G->analysis.analyse_frame)
		FrameAnalysisAfterDraw(true, nullptr);
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::ClearUnorderedAccessViewUint(THIS_
		/* [annotation] */
		__in  ID3D11UnorderedAccessView *pUnorderedAccessView,
		/* [annotation] */
		__in  const UINT Values[4])
{
	FrameAnalysisLog("ClearUnorderedAccessViewUint(pUnorderedAccessView:0x%p, Values:0x%p)\n",
			pUnorderedAccessView, Values);
	FrameAnalysisLogView(-1, "", pUnorderedAccessView);

	xxmi::d3d11::D3D11Context::ClearUnorderedAccessViewUint(pUnorderedAccessView, Values);
}

STDMETHODIMP_(void) FrameAnalysisContext::ClearUnorderedAccessViewFloat(THIS_
		/* [annotation] */
		__in  ID3D11UnorderedAccessView *pUnorderedAccessView,
		/* [annotation] */
		__in  const FLOAT Values[4])
{
	FrameAnalysisLog("ClearUnorderedAccessViewFloat(pUnorderedAccessView:0x%p, Values:0x%p)\n",
			pUnorderedAccessView, Values);
	FrameAnalysisLogView(-1, "", pUnorderedAccessView);

	xxmi::d3d11::D3D11Context::ClearUnorderedAccessViewFloat(pUnorderedAccessView, Values);
}

STDMETHODIMP_(void) FrameAnalysisContext::ClearDepthStencilView(THIS_
		/* [annotation] */
		__in  ID3D11DepthStencilView *pDepthStencilView,
		/* [annotation] */
		__in  UINT ClearFlags,
		/* [annotation] */
		__in  FLOAT Depth,
		/* [annotation] */
		__in  UINT8 Stencil)
{
	FrameAnalysisLog("ClearDepthStencilView(pDepthStencilView:0x%p, ClearFlags:%u, Depth:%f, Stencil:%u)\n",
			pDepthStencilView, ClearFlags, Depth, Stencil);
	FrameAnalysisLogView(-1, "", pDepthStencilView);

	xxmi::d3d11::D3D11Context::ClearDepthStencilView(pDepthStencilView, ClearFlags, Depth, Stencil);
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawIndexed(THIS_
		/* [annotation] */
		__in  UINT IndexCount,
		/* [annotation] */
		__in  UINT StartIndexLocation,
		/* [annotation] */
		__in  INT BaseVertexLocation)
{
	FrameAnalysisLog("DrawIndexed(IndexCount:%u, StartIndexLocation:%u, BaseVertexLocation:%u)\n",
			IndexCount, StartIndexLocation, BaseVertexLocation);

	xxmi::d3d11::D3D11Context::DrawIndexed(IndexCount, StartIndexLocation, BaseVertexLocation);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawIndexed, 0, IndexCount, 0, BaseVertexLocation, StartIndexLocation, 0, nullptr, 0);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::Draw(THIS_
		/* [annotation] */
		__in  UINT VertexCount,
		/* [annotation] */
		__in  UINT StartVertexLocation)
{
	FrameAnalysisLog("Draw(VertexCount:%u, StartVertexLocation:%u)\n",
			VertexCount, StartVertexLocation);

	xxmi::d3d11::D3D11Context::Draw(VertexCount, StartVertexLocation);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::Draw, VertexCount, 0, 0, StartVertexLocation, 0, 0, nullptr, 0);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawIndexedInstanced(THIS_
		/* [annotation] */
		__in  UINT IndexCountPerInstance,
		/* [annotation] */
		__in  UINT InstanceCount,
		/* [annotation] */
		__in  UINT StartIndexLocation,
		/* [annotation] */
		__in  INT BaseVertexLocation,
		/* [annotation] */
		__in  UINT StartInstanceLocation)
{
	FrameAnalysisLog("DrawIndexedInstanced(IndexCountPerInstance:%u, InstanceCount:%u, StartIndexLocation:%u, BaseVertexLocation:%i, StartInstanceLocation:%u)\n",
			IndexCountPerInstance, InstanceCount, StartIndexLocation, BaseVertexLocation, StartInstanceLocation);

	xxmi::d3d11::D3D11Context::DrawIndexedInstanced(IndexCountPerInstance, InstanceCount, StartIndexLocation,
			BaseVertexLocation, StartInstanceLocation);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawIndexedInstanced, 0, IndexCountPerInstance, InstanceCount, BaseVertexLocation, StartIndexLocation, StartInstanceLocation, nullptr, 0);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawInstanced(THIS_
		/* [annotation] */
		__in  UINT VertexCountPerInstance,
		/* [annotation] */
		__in  UINT InstanceCount,
		/* [annotation] */
		__in  UINT StartVertexLocation,
		/* [annotation] */
		__in  UINT StartInstanceLocation)
{
	FrameAnalysisLog("DrawInstanced(VertexCountPerInstance:%u, InstanceCount:%u, StartVertexLocation:%u, StartInstanceLocation:%u)\n",
			VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation);

	xxmi::d3d11::D3D11Context::DrawInstanced(VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawInstanced, VertexCountPerInstance, 0, InstanceCount, StartVertexLocation, 0, StartInstanceLocation, nullptr, 0);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawAuto(THIS)
{
	FrameAnalysisLog("DrawAuto()\n");

	xxmi::d3d11::D3D11Context::DrawAuto();

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawAuto, 0, 0, 0, 0, 0, 0, nullptr, 0);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawIndexedInstancedIndirect(THIS_
		/* [annotation] */
		__in  ID3D11Buffer *pBufferForArgs,
		/* [annotation] */
		__in  UINT AlignedByteOffsetForArgs)
{
	FrameAnalysisLogNoNL("DrawIndexedInstancedIndirect(pBufferForArgs:0x%p, AlignedByteOffsetForArgs:%u)",
			pBufferForArgs, AlignedByteOffsetForArgs);
	FrameAnalysisLogResourceHash(pBufferForArgs);

	xxmi::d3d11::D3D11Context::DrawIndexedInstancedIndirect(pBufferForArgs, AlignedByteOffsetForArgs);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawIndexedInstancedIndirect, 0, 0, 0, 0, 0, 0, &pBufferForArgs, AlignedByteOffsetForArgs);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::DrawInstancedIndirect(THIS_
		/* [annotation] */
		__in  ID3D11Buffer *pBufferForArgs,
		/* [annotation] */
		__in  UINT AlignedByteOffsetForArgs)
{
	FrameAnalysisLogNoNL("DrawInstancedIndirect(pBufferForArgs:0x%p, AlignedByteOffsetForArgs:%u)",
			pBufferForArgs, AlignedByteOffsetForArgs);
	FrameAnalysisLogResourceHash(pBufferForArgs);

	xxmi::d3d11::D3D11Context::DrawInstancedIndirect(pBufferForArgs, AlignedByteOffsetForArgs);

	if (G->analysis.analyse_frame) {
		DrawCallInfo call_info(DrawCall::DrawInstancedIndirect, 0, 0, 0, 0, 0, 0, &pBufferForArgs, AlignedByteOffsetForArgs);
		FrameAnalysisAfterDraw(false, &call_info);
	}
	oneshot_valid = false;
	non_draw_call_dump_counter = 0;
}

STDMETHODIMP_(void) FrameAnalysisContext::ClearRenderTargetView(THIS_
		/* [annotation] */
		__in  ID3D11RenderTargetView *pRenderTargetView,
		/* [annotation] */
		__in  const FLOAT ColorRGBA[4])
{
	FrameAnalysisLog("ClearRenderTargetView(pRenderTargetView:0x%p, ColorRGBA:0x%p)\n",
			pRenderTargetView, ColorRGBA);
	FrameAnalysisLogView(-1, "", pRenderTargetView);

	xxmi::d3d11::D3D11Context::ClearRenderTargetView(pRenderTargetView, ColorRGBA);
}

void STDMETHODCALLTYPE FrameAnalysisContext::ClearView(
		/* [annotation] */
		_In_  ID3D11View *pView,
		/* [annotation] */
		_In_  const FLOAT Color[4],
		/* [annotation] */
		_In_reads_opt_(NumRects)  const D3D11_RECT *pRect,
		UINT NumRects)
{
	FrameAnalysisLog("ClearView(pView:0x%p, Color:0x%p, pRect:0x%p)\n",
			pView, Color, pRect);
	FrameAnalysisLogView(-1, "", pView);

	xxmi::d3d11::D3D11Context::ClearView(pView, Color, pRect, NumRects);
}

// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:








// In hold mode the log stays open over several frames, and each frame numbers its draws from 1.
void FrameAnalysisContext::RestartDrawCallsOnNewFrame()
{
	if (draw_call_frame_no == G->analysis.analyse_frame_no)
		return;

	draw_call = 1;
	draw_call_frame_no = G->analysis.analyse_frame_no;
}

void FrameAnalysisContext::vFrameAnalysisLog(const char *fmt, va_list ap)
{
	wchar_t filename[MAX_PATH];

	LogDebugNoNL("FrameAnalysisContext(%s@%p)::", type_name(this), this);
	vLogDebug(fmt, ap);

	if (!G->analysis.analyse_frame) {
		if (frame_analysis_log)
			fclose(frame_analysis_log);
		frame_analysis_log = nullptr;
		return;
	}

	// DSS note: the below comment was originally referring to the C->cur_analyse_options & FrameAnalysisOptions::LOG test we used to have here,
	// but even though we removed that test this is still a good reminder for other settings as well.
	//
	// Using the global analyse options here as the local copy in the context is only updated after draw calls.
	// We could potentially process the triggers here,
	// but this function is intended to log other calls as well where that wouldn't make sense.
	// We could change it so that this is called from FrameAnalysisAfterDraw,
	// but we want to log calls for deferred contexts here as well.

	if (!frame_analysis_log) {
		// Use the original context to check the type, otherwise we will recursively call ourselves:
		if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
			swprintf_s(filename, MAX_PATH, L"%ls\\log.txt", G->analysis.ANALYSIS_PATH);
		else
			swprintf_s(filename, MAX_PATH, L"%ls\\log-0x%p.txt", G->analysis.ANALYSIS_PATH, this);

		frame_analysis_log = _wfsopen(filename, L"w", _SH_DENYNO);
		if (!frame_analysis_log) {
			LogInfoW(L"Error opening %s\n", filename);
			return;
		}
		draw_call = 1;

		fprintf(frame_analysis_log, "analyse_options: %08x\n", G->analysis.cur_analyse_options);
	}

	RestartDrawCallsOnNewFrame();

	// We don't allow hold to be changed mid-frame due to potential for filename conflicts,
	// so use def_analyse_options:
	if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)
		fprintf(frame_analysis_log, "%u.", G->analysis.analyse_frame_no);
	fprintf(frame_analysis_log, "%06u ", draw_call);

	vfprintf(frame_analysis_log, fmt, ap);
}

void FrameAnalysisContext::vFrameAnalysisLogW(const wchar_t* fmt, va_list ap)
{
	wchar_t filename[MAX_PATH];

	LogDebugNoNL("FrameAnalysisContext(%s@%p)::", type_name(this), this);
	vLogDebugW(fmt, ap);

	if (!G->analysis.analyse_frame) {
		if (frame_analysis_log)
			fclose(frame_analysis_log);
		frame_analysis_log = nullptr;
		return;
	}

	// DSS note: the below comment was originally referring to the C->cur_analyse_options & FrameAnalysisOptions::LOG test we used to have here,
	// but even though we removed that test this is still a good reminder for other settings as well.
	//
	// Using the global analyse options here as the local copy in the context is only updated after draw calls.
	// We could potentially process the triggers here,
	// but this function is intended to log other calls as well where that wouldn't make sense.
	// We could change it so that this is called from FrameAnalysisAfterDraw,
	// but we want to log calls for deferred contexts here as well.

	if (!frame_analysis_log) {
		// Use the original context to check the type, otherwise we will recursively call ourselves:
		if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
			swprintf_s(filename, MAX_PATH, L"%ls\\log.txt", G->analysis.ANALYSIS_PATH);
		else
			swprintf_s(filename, MAX_PATH, L"%ls\\log-0x%p.txt", G->analysis.ANALYSIS_PATH, this);

		frame_analysis_log = _wfsopen(filename, L"w", _SH_DENYNO);
		if (!frame_analysis_log) {
			LogInfoW(L"Error opening %s\n", filename);
			return;
		}
		draw_call = 1;

		fprintf(frame_analysis_log, "analyse_options: %08x\n", G->analysis.cur_analyse_options);
	}

	RestartDrawCallsOnNewFrame();

	// We don't allow hold to be changed mid-frame due to potential for filename conflicts,
	// so use def_analyse_options:
	if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)
		fprintf(frame_analysis_log, "%u.", G->analysis.analyse_frame_no);
	fprintf(frame_analysis_log, "%06u ", draw_call);

	vfwprintf(frame_analysis_log, fmt, ap);
}

void FrameAnalysisContext::FrameAnalysisLog(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vFrameAnalysisLog(fmt, ap);
	va_end(ap);
}

void FrameAnalysisContext::FrameAnalysisLogW(const wchar_t* fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	vFrameAnalysisLogW(fmt, ap);
	va_end(ap);
}

static void FrameAnalysisLogSlot(FILE *frame_analysis_log, int slot, const char *slot_name)
{
	if (slot_name)
		fprintf(frame_analysis_log, "       %s:", slot_name);
	else if (slot != -1)
		fprintf(frame_analysis_log, "       %u:", slot);
}

void FrameAnalysisContext::FrameAnalysisLogResourceHashInline(ID3D11Resource *resource, ID3D11View* view)
{
	uint32_t hash, orig_hash;
	struct ResourceHandleInfo *handle;
	struct ResourceHashInfo *info;

	if (!G->analysis.analyse_frame || !frame_analysis_log || !resource)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	EnterCriticalSectionPretty(&G->locks.mResourcesLock);

	try {
		handle = &G->resources_d3d11.mResources.at(resource);

		hash = handle->hash;
		orig_hash = handle->orig_hash;

		if (hash)
			fprintf(frame_analysis_log, " hash=%08x", hash);

		if (orig_hash != hash)
			fprintf(frame_analysis_log, " orig_hash=%08x", orig_hash);

		info = &G->resources_d3d11.mResourceInfo.at(orig_hash);

		if (info->hash_contaminated) {
			fprintf(frame_analysis_log, " hash_contamination=");

			if (!info->map_contamination.empty())
				fprintf(frame_analysis_log, "Map,");

			if (!info->update_contamination.empty())
				fprintf(frame_analysis_log, "UpdateSubresource,");

			if (!info->copy_contamination.empty())
				fprintf(frame_analysis_log, "CopyResource,");

			if (!info->region_contamination.empty())
				fprintf(frame_analysis_log, "UpdateSubresourceRegion,");
		}

		uint64_t dhash = 0;

		if (GetDhash(this, resource, G->resources.dhash_mip_size, G->resources.dhash_allow_rehash, dhash, view))
			fprintf(frame_analysis_log, " dhash=%016llx", dhash);

	} catch (std::out_of_range) {
	}

	LeaveCriticalSection(&G->locks.mResourcesLock);
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void FrameAnalysisContext::FrameAnalysisLogResourceHash(ID3D11Resource* resource, ID3D11View* view)
{
	// Always complete the line in the debug log:
	LogDebug("\n");

	if (!G->analysis.analyse_frame || !frame_analysis_log)
		return;

	FrameAnalysisLogResourceHashInline(resource, view);

	fprintf(frame_analysis_log, "\n");
}

void FrameAnalysisContext::FrameAnalysisLogResource(int slot, const char *slot_name, ID3D11Resource *resource, ID3D11View* view)
{
	if (!resource || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	FrameAnalysisLogSlot(frame_analysis_log, slot, slot_name);
	fprintf(frame_analysis_log, " resource=0x%p", resource);

	FrameAnalysisLogResourceHash(resource, view);
}

void FrameAnalysisContext::FrameAnalysisLogView(int slot, const char *slot_name, ID3D11View *view)
{
	ID3D11Resource *resource;

	if (!view || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	FrameAnalysisLogSlot(frame_analysis_log, slot, slot_name);
	fprintf(frame_analysis_log, " view=0x%p", view);

	view->GetResource(&resource);
	if (!resource)
		return;

	FrameAnalysisLogResource(-1, nullptr, resource, view);

	resource->Release();
}

void FrameAnalysisContext::FrameAnalysisLogResourceArray(UINT start, UINT len, ID3D11Resource *const *ppResources)
{
	UINT i;

	if (!ppResources || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	for (i = 0; i < len; i++)
		FrameAnalysisLogResource(start + i, nullptr, ppResources[i]);
}

void FrameAnalysisContext::FrameAnalysisLogViewArray(UINT start, UINT len, ID3D11View *const *ppViews)
{
	UINT i;

	if (!ppViews || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	for (i = 0; i < len; i++)
		FrameAnalysisLogView(start + i, nullptr, ppViews[i]);
}

void FrameAnalysisContext::FrameAnalysisLogMiscArray(UINT start, UINT len, void *const *array)
{
	UINT i;
	void *item;

	if (!array || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	for (i = 0; i < len; i++) {
		item = array[i];
		if (item) {
			FrameAnalysisLogSlot(frame_analysis_log, start + i, nullptr);
			fprintf(frame_analysis_log, " handle=0x%p\n", item);
		}
	}
}

static void FrameAnalysisLogQuery(ID3D11Query *query)
{
	D3D11_QUERY_DESC desc;

	query->GetDesc(&desc);
}

void FrameAnalysisContext::FrameAnalysisLogAsyncQuery(ID3D11Asynchronous *async)
{
	AsyncQueryType type;
	ID3D11Query *query;
	ID3D11Predicate *predicate;
	D3D11_QUERY_DESC desc;

	// Always complete the line in the debug log:
	LogDebug("\n");

	if (!G->analysis.analyse_frame || !frame_analysis_log)
		return;

	if (!async) {
		fprintf(frame_analysis_log, "\n");
		return;
	}

	try {
		type = G->resources_d3d11.mQueryTypes.at(async);
	} catch (std::out_of_range) {
		return;
	}

	switch (type) {
		case AsyncQueryType::QUERY:
			fprintf(frame_analysis_log, " type=query query=");
			query = static_cast<ID3D11Query*>(async);
			query->GetDesc(&desc);
			break;
		case AsyncQueryType::PREDICATE:
			fprintf(frame_analysis_log, " type=predicate query=");
			predicate = static_cast<ID3D11Predicate*>(async);
			predicate->GetDesc(&desc);
			break;
		case AsyncQueryType::COUNTER:
			fprintf(frame_analysis_log, " type=performance\n");
			// Don't care about this, and it's a different DESC
			return;
		default:
			// Should not happen
			return;
	}

	switch (desc.Query) {
		case D3D11_QUERY_EVENT:
			fprintf(frame_analysis_log, "event");
			break;
		case D3D11_QUERY_OCCLUSION:
			fprintf(frame_analysis_log, "occlusion");
			break;
		case D3D11_QUERY_TIMESTAMP:
			fprintf(frame_analysis_log, "timestamp");
			break;
		case D3D11_QUERY_TIMESTAMP_DISJOINT:
			fprintf(frame_analysis_log, "timestamp_disjoint");
			break;
		case D3D11_QUERY_PIPELINE_STATISTICS:
			fprintf(frame_analysis_log, "pipeline_statistics");
			break;
		case D3D11_QUERY_OCCLUSION_PREDICATE:
			fprintf(frame_analysis_log, "occlusion_predicate");
			break;
		case D3D11_QUERY_SO_STATISTICS:
			fprintf(frame_analysis_log, "so_statistics");
			break;
		case D3D11_QUERY_SO_OVERFLOW_PREDICATE:
			fprintf(frame_analysis_log, "so_overflow_predicate");
			break;
		case D3D11_QUERY_SO_STATISTICS_STREAM0:
			fprintf(frame_analysis_log, "so_statistics_stream0");
			break;
		case D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM0:
			fprintf(frame_analysis_log, "so_overflow_predicate_stream0");
			break;
		case D3D11_QUERY_SO_STATISTICS_STREAM1:
			fprintf(frame_analysis_log, "so_statistics_stream1");
			break;
		case D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM1:
			fprintf(frame_analysis_log, "so_overflow_predicate_stream1");
			break;
		case D3D11_QUERY_SO_STATISTICS_STREAM2:
			fprintf(frame_analysis_log, "so_statistics_stream2");
			break;
		case D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM2:
			fprintf(frame_analysis_log, "so_overflow_predicate_stream2");
			break;
		case D3D11_QUERY_SO_STATISTICS_STREAM3:
			fprintf(frame_analysis_log, "so_statistics_stream3");
			break;
		case D3D11_QUERY_SO_OVERFLOW_PREDICATE_STREAM3:
			fprintf(frame_analysis_log, "so_overflow_predicate_stream3");
			break;
		default:
			fprintf(frame_analysis_log, "?");
			break;
	}
	fprintf(frame_analysis_log, " MiscFlags=0x%x\n", desc.MiscFlags);
}

void FrameAnalysisContext::FrameAnalysisLogData(void *buf, UINT size)
{
	unsigned char *ptr = static_cast<unsigned char*>(buf);
	UINT i;

	if (!buf || !size || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	fprintf(frame_analysis_log, "    data: ");
	for (i = 0; i < size; i++, ptr++)
		fprintf(frame_analysis_log, "%02x", *ptr);
	fprintf(frame_analysis_log, "\n");
}

void FrameAnalysisContext::FrameAnalysisLogConstantBuffer(int slot, char* slot_name, ID3D11Resource* resource, UINT first_constant, UINT num_constants)
{
	if (!resource || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	FrameAnalysisLogSlot(frame_analysis_log, slot, slot_name);
	fprintf(frame_analysis_log, " resource=0x%p", resource);

	FrameAnalysisLogResourceHashInline(resource);

	fprintf(frame_analysis_log, " first_constant=%u num_constants=%u", first_constant, num_constants);

	fprintf(frame_analysis_log, "\n");
	LogDebug("\n");
}

void FrameAnalysisContext::FrameAnalysisLogConstantBufferArray(UINT start, UINT len, ID3D11Resource* const* ppResources, const UINT* pFirstConstant, const UINT* pNumConstants)
{
	UINT i;

	if (!ppResources || !G->analysis.analyse_frame || !frame_analysis_log)
		return;

	for (i = 0; i < len; i++)
		FrameAnalysisLogConstantBuffer(start + i, nullptr, ppResources[i], pFirstConstant ? pFirstConstant[i] : 0, pNumConstants ? pNumConstants[i] : 0);
}
