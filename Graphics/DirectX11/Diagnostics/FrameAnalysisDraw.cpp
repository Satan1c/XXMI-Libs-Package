// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:

#include "../../../Platform/Windows/Os/lock.h"

#include "FrameAnalysis.h"
#include "../D3D11Device.h"
#include "../globals.h"
#include "../../../Graphics/DirectX11/Input/input.h"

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
#include "FrameAnalysisInternal.h"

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
