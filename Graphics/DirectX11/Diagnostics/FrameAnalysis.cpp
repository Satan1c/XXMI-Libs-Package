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

FrameAnalysisContext::FrameAnalysisContext(ID3D11Device1 *pDevice, ID3D11DeviceContext1 *pContext) :
	xxmi::d3d11::D3D11Context(pDevice, pContext)
{
	analyse_options = FrameAnalysisOptions::INVALID;
	oneshot_analyse_options = FrameAnalysisOptions::INVALID;
	oneshot_valid = false;
	frame_analysis_log = nullptr;
	draw_call = 0;
	non_draw_call_dump_counter = 0;
}

FrameAnalysisContext::~FrameAnalysisContext()
{
	if (frame_analysis_log)
		fclose(frame_analysis_log);
}

void FrameAnalysisContext::FrameAnalysisClearRT(ID3D11RenderTargetView *target)
{
	FLOAT colour[4] = {0,0,0,0};
	ID3D11Resource *resource = nullptr;

	// FIXME: Do this before each draw call instead of when render targets are assigned to fix assigned render targets not being cleared,
	// and work better with frame analysis triggers

	if (!(G->analysis.cur_analyse_options & FrameAnalysisOptions::CLEAR_RT))
		return;

	// Use the address of the resource rather than the view to determine if we have seen it before so we don't clear a render target that is simply used as several different types of views:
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

	if (!(G->analysis.cur_analyse_options & FrameAnalysisOptions::CLEAR_RT))
		return;

	// Use the address of the resource rather than the view to determine if we have seen it before so we don't clear a render target that is simply used as several different types of views:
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
		G->analysis.cur_analyse_options &= (FrameAnalysisOptions)~FrameAnalysisOptions::PERSIST;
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
			// If we are dumping specific buffer binds slots default to txt, otherwise buffers aren't dumped by default:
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

	// Update: We now have an option to allow analysis on deferred contexts, because it can still be useful to dump some types of resources in these cases.
	// Render and depth targets will be pretty useless, and their use in texture slots will be similarly useless,
	// but textures that come from the CPU, constant buffers, vertex buffers, etc that aren't changed on the GPU can still be useful.
	//
	// Later we might want to think about ways  we could analyse render
	// targets & UAVs in deferred contexts - a simple approach would be to dump out the back buffer after executing a command list in the immediate context, however this would only show the combined result of all the draw calls from the deferred context, and not the results of the individual draw operations.
	//
	// Another more in-depth approach would be to create the stereo resources now and issue the reverse blits,
	// then dump them all after executing the command list. Note that the NVAPI call is not per-context and therefore may have threading issues,
	// and it's not clear if it would have to be enabled while submitting the copy commands in the deferred context,
	// or while playing the command queue in the immediate context, or both.
	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_MASK) &&
	   (GetPassThroughOrigContext1()->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) {
		draw_call++;
		return;
	}

	analyse_options &= (FrameAnalysisOptions)~FrameAnalysisOptions::STEREO_MASK;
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

	analyse_options = G->analysis.cur_analyse_options;

	if (!(analyse_options & type_mask))
		return;

	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_MASK) &&
	   (GetPassThroughOrigContext1()->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE)) {
		FALogInfo(L"WARNING: dump_on_%ls used on deferred context, but no deferred_ctx options enabled\n", type);
		non_draw_call_dump_counter++;
		return;
	}

	// Don't bother trying to dump as stereo - Map/Unmap/Update are inherently mono
	analyse_options &= (FrameAnalysisOptions)~FrameAnalysisOptions::STEREO_MASK;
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
		// If the dump command is used, the user probably expects it to just work, so turn on dumping from deferred contexts.
		// This generally should be fine since the dump command is only used for specific resources and so we are likely to be able to fit them all in memory.
		// We can't afford the same to analyse_options though.
		analyse_options |= FrameAnalysisOptions::DEFRD_CTX_DELAY;
	}

	analyse_options &= (FrameAnalysisOptions)~FrameAnalysisOptions::STEREO_MASK;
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
