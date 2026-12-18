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
#include <unordered_map>
#include "FrameAnalysisInternal.h"

static unordered_map<ID3D11CommandList*, FrameAnalysisDeferredBuffersPtr> frame_analysis_deferred_buffer_lists;
static unordered_map<ID3D11CommandList*, FrameAnalysisDeferredTex2DPtr> frame_analysis_deferred_tex2d_lists;

ID3D11DeviceContext* FrameAnalysisContext::GetDumpingContext()
{
	if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
		return GetPassThroughOrigContext1();

	if (analyse_options & FrameAnalysisOptions::DEFRD_CTX_IMM) {
		// Experimental deferred context support: Use the immediate context to stage a resource back to the CPU and dump it to disk,
		// before the deferred command list has executed. This may not be thread safe.
		return GetD3D11Device()->GetPassThroughOrigContext1();
	}

	// Alternate experimental deferred context support - in this mode we are back to using the current context,
	// but we will delay CPU reads until the command list is executed in the immediate context.
	return GetPassThroughOrigContext1();
}

void FrameAnalysisContext::Dump2DResourceImmediateCtx(ID3D11Texture2D *staging,
		wstring filename, D3D11_TEXTURE2D_DESC *orig_desc, DXGI_FORMAT format)
{
	HRESULT hr = S_OK;
	wchar_t dedupe_filename[MAX_PATH];
	wstring save_filename;
	const wchar_t *wic_ext = L".jpg";
	size_t ext, save_ext;

	save_filename = dedupe_tex2d_filename(staging, orig_desc, dedupe_filename, MAX_PATH, filename.c_str(), format);

	ext = filename.find_last_of(L'.');
	save_ext = save_filename.find_last_of(L'.');
	if (ext == wstring::npos || save_ext == wstring::npos) {
		FALogErr(L"Dump2DResource: Filename missing extension\n");
		return;
	}

	// Needs to be called at some point before SaveXXXTextureToFile:
	EnsureCOM();

	if ((analyse_options & FrameAnalysisOptions::FMT_2D_JPS) ||
	    (analyse_options & FrameAnalysisOptions::FMT_2D_AUTO)) {
		// save a JPS file. This will be missing extra channels (e.g. transparency, depth buffer,
		// specular power, etc) or bit depth that can be found in the DDS file, but is generally easier to work with.
		//
		// Not all formats can be saved as JPS with this function - if only dump_rt was specified
		// (as opposed to dump_rt_jps) we will dump out DDS files for those instead.
		filename.replace(ext, wstring::npos, wic_ext);
		save_filename.replace(save_ext, wstring::npos, wic_ext);
		FALogInfo(L"Dumping Texture2D %ls -> %ls\n", filename.c_str(), save_filename.c_str());

		hr = S_OK;
		if (GetFileAttributes(save_filename.c_str()) == INVALID_FILE_ATTRIBUTES)
			hr = DirectX::SaveWICTextureToFile(GetDumpingContext(), staging, GUID_ContainerFormatJpeg, save_filename.c_str());
		link_deduplicated_files(filename.c_str(), save_filename.c_str());
	}


	if ((analyse_options & FrameAnalysisOptions::FMT_2D_DDS) ||
	   ((analyse_options & FrameAnalysisOptions::FMT_2D_AUTO) && FAILED(hr))) {
		filename.replace(ext, wstring::npos, L".dds");
		save_filename.replace(save_ext, wstring::npos, L".dds");
		FALogInfo(L"Dumping Texture2D %ls -> %ls\n", filename.c_str(), save_filename.c_str());

		hr = S_OK;
		if (GetFileAttributes(save_filename.c_str()) == INVALID_FILE_ATTRIBUTES)
		{
			if (G->resources.dump_mips)
			{
				// Capture the entire texture, including its mip chain.
				DirectX::ScratchImage image;
				hr = DirectX::CaptureTexture(GetD3D11Device()->GetPassThroughOrigDevice1(), GetDumpingContext(), staging, image);

				// Save all images and mip levels to DDS.
				if (SUCCEEDED(hr))
					hr = DirectX::SaveToDDSFile(image.GetImages(), image.GetImageCount(), image.GetMetadata(), DirectX::DDS_FLAGS_NONE, save_filename.c_str());
			}
			else
			{
				hr = DirectX::SaveDDSTextureToFile(GetDumpingContext(), staging, save_filename.c_str());
			}
		}
		link_deduplicated_files(filename.c_str(), save_filename.c_str());
	}

	if (FAILED(hr))
		FALogErr(L"Failed to dump Texture2D %ls -> %ls: 0x%x\n", filename.c_str(), save_filename.c_str(), hr);

	if (analyse_options & FrameAnalysisOptions::FMT_DESC) {
		filename.replace(ext, wstring::npos, L".dsc");
		save_filename.replace(save_ext, wstring::npos, L".dsc");
		FALogInfo(L"Dumping Texture2D %ls -> %ls\n", filename.c_str(), save_filename.c_str());

		if (GetFileAttributes(save_filename.c_str()) == INVALID_FILE_ATTRIBUTES)
			DumpDesc(orig_desc, save_filename.c_str());
		link_deduplicated_files(filename.c_str(), save_filename.c_str());
	}
}

void FrameAnalysisContext::Dump2DResource(ID3D11Texture2D *resource, wchar_t
		*filename, D3D11_TEXTURE2D_DESC *orig_desc, DXGI_FORMAT format)
{
	HRESULT hr = S_OK;
	ID3D11Texture2D *staging = resource;
	D3D11_TEXTURE2D_DESC staging_desc, *desc = orig_desc;

	// In order to de-dupe Texture2D resources, we need to compare their contents before dumping them to a file,
	// so we copy them into a staging resource (if we did not already do so earlier for the reverse stereo blit).
	// DirectXTK will notice this has been done and skip doing it again.
	resource->GetDesc(&staging_desc);
	if ((staging_desc.Usage != D3D11_USAGE_STAGING) || !(staging_desc.CPUAccessFlags & D3D11_CPU_ACCESS_READ) || (staging_desc.Format != format)) {
		hr = StageResource(resource, &staging_desc, &staging, format);
		if (FAILED(hr))
			return;
	}

	if (!orig_desc)
		desc = &staging_desc;

	if (!DeferDump2DResource(staging, filename, desc, format))
		Dump2DResourceImmediateCtx(staging, filename, desc, format);

	if (staging != resource)
		staging->Release();
}

HRESULT FrameAnalysisContext::CreateStagingResource(ID3D11Texture2D **resource,
		D3D11_TEXTURE2D_DESC desc, bool msaa, DXGI_FORMAT format)
{
	HRESULT hr;

	// NOTE: desc is passed by value - this is intentional so we don't
	// modify desc in the caller

	if (msaa) {
		// Resolving MSAA requires these flags:
		desc.Usage = D3D11_USAGE_DEFAULT;
		desc.CPUAccessFlags = 0;
	} else {
		// Make this a staging resource to save DirectXTK having to create it's own staging resource.
		desc.Usage = D3D11_USAGE_STAGING;
		desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
	}

	// Clear out bind flags that may prevent the copy from working:
	desc.BindFlags = 0;

	// Mip maps requires bind flags, but we set them to 0: Open question: possibly want a whitelist instead?
	// DirectXTK only allows D3D11_RESOURCE_MISC_TEXTURECUBE
	desc.MiscFlags &= ~D3D11_RESOURCE_MISC_GENERATE_MIPS;

	// Must resolve MSAA surfaces before the reverse stereo blit:
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;

	// We want the staging resource to be fully typed if possible, to maximise compatibility with other programs that won't necessarily know what to do with a typeless resource
	// (including texconv from DirectXTex). Since views must be fully typed, we can usually use the format from the view used to obtain this resource.
	if (format != DXGI_FORMAT_UNKNOWN)
		desc.Format = format;

	LockResourceCreationMode();

	hr = GetD3D11Device()->GetPassThroughOrigDevice1()->CreateTexture2D(&desc, nullptr, resource);

	UnlockResourceCreationMode();

	return hr;
}

HRESULT FrameAnalysisContext::ResolveMSAA(ID3D11Texture2D *src,
		D3D11_TEXTURE2D_DESC *srcDesc, ID3D11Texture2D **dst, DXGI_FORMAT format)
{
	ID3D11Texture2D *resolved = nullptr;
	UINT item, level, index;
	HRESULT hr;

	*dst = nullptr;

	if (srcDesc->SampleDesc.Count <= 1)
		return S_OK;

	// Resolve MSAA surfaces. Procedure copied from DirectXTK These need to have D3D11_USAGE_DEFAULT to resolve,
	// so we need yet another intermediate texture:
	hr = CreateStagingResource(&resolved, *srcDesc, true, format);
	if (FAILED(hr)) {
		FALogErr(L"ResolveMSAA failed to create intermediate texture: 0x%x\n", hr);
		return hr;
	}

	DXGI_FORMAT fmt = EnsureNotTypeless(srcDesc->Format);
	UINT support = 0;

	hr = GetD3D11Device()->GetPassThroughOrigDevice1()->CheckFormatSupport( fmt, &support );
	if (FAILED(hr) || !(support & D3D11_FORMAT_SUPPORT_MULTISAMPLE_RESOLVE)) {
		FALogErr(L"ResolveMSAA cannot resolve MSAA format %d\n", fmt);
		goto err_release;
	}

	for (item = 0; item < srcDesc->ArraySize; item++) {
		for (level = 0; level < srcDesc->MipLevels; level++) {
			index = D3D11CalcSubresource(level, item, std::max(srcDesc->MipLevels, 1u));
			GetDumpingContext()->ResolveSubresource(resolved, index, src, index, fmt);
		}
	}

	*dst = resolved;
	return S_OK;

err_release:
	resolved->Release();
	return hr;
}

HRESULT FrameAnalysisContext::StageResource(ID3D11Texture2D *src,
		D3D11_TEXTURE2D_DESC *srcDesc, ID3D11Texture2D **dst, DXGI_FORMAT format)
{
	ID3D11Texture2D *staging = nullptr;
	ID3D11Texture2D *resolved = nullptr;
	HRESULT hr;

	*dst = nullptr;

	hr = CreateStagingResource(&staging, *srcDesc, false, format);
	if (FAILED(hr)) {
		FALogErr(L"StageResource failed to create intermediate texture: 0x%x\n", hr);
		return hr;
	}

	hr = ResolveMSAA(src, srcDesc, &resolved, format);
	if (FAILED(hr))
		goto err_release;
	if (resolved)
		src = resolved;

	GetDumpingContext()->CopyResource(staging, src);

	if (resolved)
		resolved->Release();

	*dst = staging;
	return S_OK;

err_release:
	if (staging)
		staging->Release();
	return hr;
}

template <typename DescType>
void FrameAnalysisContext::DumpDesc(DescType *desc, const wchar_t *filename)
{
	FILE *fd = nullptr;
	char buf[256];
	errno_t err;

	StrResourceDesc(buf, 256, desc);

	err = wfopen_ensuring_access(&fd, filename, L"w");
	if (!fd) {
		FALogErr(L"Unable to create %ls: %u\n", filename, err);
		return;
	}
	fwrite(buf, 1, strlen(buf), fd);
	putc('\n', fd);
	fclose(fd);
}

bool FrameAnalysisContext::DeferDump2DResource(ID3D11Texture2D *staging,
		wchar_t *filename, D3D11_TEXTURE2D_DESC *orig_desc, DXGI_FORMAT format)
{
	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_DELAY))
		return false;

	if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
		return false;

	if (!deferred_tex2d) {
		deferred_tex2d = make_unique<FrameAnalysisDeferredTex2D>();
		FALogInfo(L"Creating deferred staging Texture2D list %p on context %p\n", deferred_tex2d.get(), this);
	}

	FALogInfo(L"Deferring Texture2D dump: %ls\n", filename);
	deferred_tex2d->emplace_back(analyse_options, staging, filename, orig_desc, format);

	return true;
}

bool FrameAnalysisContext::DeferDumpBuffer(ID3D11Buffer *staging,
		D3D11_BUFFER_DESC *orig_desc, wchar_t *filename,
		FrameAnalysisOptions buf_type_mask, int idx, DXGI_FORMAT ib_fmt,
		UINT stride, UINT offset, UINT first, UINT count, xxmi::d3d11::D3D11InputLayout *layout,
		D3D11_PRIMITIVE_TOPOLOGY topology, DrawCallInfo *call_info,
		ID3D11Buffer *staged_ib_for_vb, UINT ib_off_for_vb)
{
	if (!(analyse_options & FrameAnalysisOptions::DEFRD_CTX_DELAY))
		return false;

	if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE)
		return false;

	if (!deferred_buffers) {
		deferred_buffers = make_unique<FrameAnalysisDeferredBuffers>();
		FALogInfo(L"Creating deferred staging Buffer list %p on context %p\n", deferred_buffers.get(), this);
	}

	FALogInfo(L"Deferring Buffer dump: %ls\n", filename);
	deferred_buffers->emplace_back(analyse_options, staging, orig_desc, filename,
			buf_type_mask, idx, ib_fmt, stride, offset, first, count, layout,
			topology, call_info, staged_ib_for_vb, ib_off_for_vb);
	return true;
}

void FrameAnalysisContext::dump_deferred_resources(ID3D11CommandList *command_list)
{
	FrameAnalysisDeferredBuffersPtr deferred_buffers = nullptr;
	FrameAnalysisDeferredTex2DPtr deferred_tex2d = nullptr;

	if (!command_list)
		return;

	if (frame_analysis_deferred_buffer_lists.empty() && frame_analysis_deferred_tex2d_lists.empty())
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	try {
		deferred_buffers = std::move(frame_analysis_deferred_buffer_lists.at(command_list));
		frame_analysis_deferred_buffer_lists.erase(command_list);
	} catch (std::out_of_range) {}
	if (deferred_buffers) {
		for (FrameAnalysisDeferredDumpBufferArgs &i : *deferred_buffers) {
			// Process key inputs to allow user to abort long running frame analysis sessions:
			DispatchInputEvents(GetD3D11Device());
			if (!G->analysis.analyse_frame)
				break;

			this->analyse_options = i.analyse_options;
			DumpBufferImmediateCtx(i.staging.Get(), &i.orig_desc,
					i.filename, i.buf_type_mask, i.idx,
					i.ib_fmt, i.stride, i.offset, i.first,
					i.count, i.layout.Get(), i.topology, &i.call_info,
					i.staged_ib_for_vb.Get(), i.ib_off_for_vb);
		}
	}

	try {
		deferred_tex2d = std::move(frame_analysis_deferred_tex2d_lists.at(command_list));
		frame_analysis_deferred_tex2d_lists.erase(command_list);
	} catch (std::out_of_range) {}
	if (deferred_tex2d) {
		for (FrameAnalysisDeferredDumpTex2DArgs &i : *deferred_tex2d) {
			// Process key inputs to allow user to abort long running frame analysis sessions:
			DispatchInputEvents(GetD3D11Device());
			if (!G->analysis.analyse_frame)
				break;

			this->analyse_options = i.analyse_options;
			Dump2DResourceImmediateCtx(i.staging.Get(), i.filename, &i.orig_desc, i.format);
		}
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void FrameAnalysisContext::finish_deferred_resources(ID3D11CommandList *command_list)
{
	if (!command_list || (!deferred_buffers && !deferred_tex2d))
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (deferred_buffers) {
		FALogInfo(L"Finishing deferred staging Buffer list %p on context %p\n", deferred_buffers.get(), this);
		frame_analysis_deferred_buffer_lists.erase(command_list);
		frame_analysis_deferred_buffer_lists.emplace(command_list, std::move(deferred_buffers));
	}

	if (deferred_tex2d) {
		FALogInfo(L"Finishing deferred staging Texture2D list %p on context %p\n", deferred_tex2d.get(), this);
		frame_analysis_deferred_tex2d_lists.erase(command_list);
		frame_analysis_deferred_tex2d_lists.emplace(command_list, std::move(deferred_tex2d));
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void FrameAnalysisContext::determine_vb_count(UINT *count, ID3D11Buffer *staged_ib_for_vb,
		DrawCallInfo *call_info, UINT ib_off_for_vb, DXGI_FORMAT ib_fmt)
{
	D3D11_MAPPED_SUBRESOURCE ib_map;
	UINT i, ib_start, ib_end, max_vertex = 0;
	D3D11_BUFFER_DESC ib_desc;
	uint16_t *buf16;
	uint32_t *buf32;
	HRESULT hr;

	// If an indexed draw call is in use, we don't explicitly know how many vertices we will need to dump from the vertex buffer,
	// so we used to dump every vertex from the offset/first to the end of the buffer. This worked,
	// but resulted in many quite large text files with lots of overlap for games that used larger vertex buffers to cover many objects
	// (e.g. Witcher 3). This function scans over the staged index buffer from the draw call to find the largest vertex it refers to determine how many vertices we will need to dump.

	if (!staged_ib_for_vb || !call_info || call_info->IndexCount == 0)
		return;

	hr = GetDumpingContext()->Map(staged_ib_for_vb, 0, D3D11_MAP_READ, 0, &ib_map);
	if (FAILED(hr)) {
		FALogErr(L"determine_vb_count failed to map index buffer staging resource: 0x%x\n", hr);
		return;
	}

	buf16 = (uint16_t*)ib_map.pData;
	buf32 = (uint32_t*)ib_map.pData;

	staged_ib_for_vb->GetDesc(&ib_desc);

	switch(ib_fmt) {
	case DXGI_FORMAT_R16_UINT:
		ib_start = ib_off_for_vb / 2 + call_info->FirstIndex;
		ib_end = ib_desc.ByteWidth / 2;
		if (call_info->IndexCount)
			ib_end = std::min(ib_end, ib_start + call_info->IndexCount);

		for (i = ib_start; i < ib_end; i++)
			max_vertex = std::max(max_vertex, (UINT)buf16[i]);
		*count = max_vertex + 1;
		break;
	case DXGI_FORMAT_R32_UINT:
		ib_start = ib_off_for_vb / 4 + call_info->FirstIndex;
		ib_end = ib_desc.ByteWidth / 4;
		if (call_info->IndexCount)
			ib_end = std::min(ib_end, ib_start + call_info->IndexCount);

		for (i = ib_start; i < ib_end; i++)
			max_vertex = std::max(max_vertex, buf32[i]);
		*count = max_vertex + 1;
		break;
	}

	GetDumpingContext()->Unmap(staged_ib_for_vb, 0);
}

void FrameAnalysisContext::DumpBufferImmediateCtx(ID3D11Buffer *staging, D3D11_BUFFER_DESC *orig_desc,
		wstring filename, FrameAnalysisOptions buf_type_mask, int idx,
		DXGI_FORMAT ib_fmt, UINT stride, UINT offset, UINT first, UINT count, xxmi::d3d11::D3D11InputLayout *layout,
		D3D11_PRIMITIVE_TOPOLOGY topology, DrawCallInfo *call_info,
		ID3D11Buffer *staged_ib_for_vb, UINT ib_off_for_vb)
{
	wchar_t bin_filename[MAX_PATH], txt_filename[MAX_PATH];
	D3D11_MAPPED_SUBRESOURCE map;
	HRESULT hr;
	FILE *fd = nullptr;
	wchar_t *bin_ext;
	size_t ext;
	errno_t err;

	hr = GetDumpingContext()->Map(staging, 0, D3D11_MAP_READ, 0, &map);
	if (FAILED(hr)) {
		FALogErr(L"DumpBuffer failed to map staging resource: 0x%x\n", hr);
		return;
	}

	dedupe_buf_filename(staging, orig_desc, &map, bin_filename, MAX_PATH);

	ext = filename.find_last_of(L'.');
	bin_ext = wcsrchr(bin_filename, L'.');
	if (ext == wstring::npos || !bin_ext) {
		FALogErr(L"DumpBuffer: Filename missing extension\n");
		goto out_unmap;
	}

	if (analyse_options & FrameAnalysisOptions::FMT_BUF_BIN) {
		filename.replace(ext, wstring::npos, L".buf");
		wcscpy_s(bin_ext, MAX_PATH + bin_filename - bin_ext, L".buf");
		FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), bin_filename);

		if (GetFileAttributes(bin_filename) == INVALID_FILE_ATTRIBUTES) {
			err = wfopen_ensuring_access(&fd, bin_filename, L"wb");
			if (!fd) {
				FALogErr(L"Unable to create %ls: %u\n", bin_filename, err);
				goto out_unmap;
			}
			fwrite(map.pData, 1, orig_desc->ByteWidth, fd);
			fclose(fd);
		}
		link_deduplicated_files(filename.c_str(), bin_filename);
	}

	if (analyse_options & FrameAnalysisOptions::FMT_BUF_TXT) {
		filename.replace(ext, wstring::npos, L".txt");

		if (buf_type_mask & FrameAnalysisOptions::DUMP_CB) {
			dedupe_buf_filename_txt(bin_filename, txt_filename, MAX_PATH, 'c', idx, stride, offset);
			FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), txt_filename);
			if (GetFileAttributes(txt_filename) == INVALID_FILE_ATTRIBUTES) {
				DumpBufferTxt(txt_filename, &map, orig_desc->ByteWidth, 'c', idx, stride, offset);
			}
		} else if (buf_type_mask & FrameAnalysisOptions::DUMP_VB) {
			determine_vb_count(&count, staged_ib_for_vb, call_info, ib_off_for_vb, ib_fmt);
			dedupe_buf_filename_vb_txt(bin_filename, txt_filename, MAX_PATH, idx, stride, offset, first, count, layout, topology, call_info);
			FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), txt_filename);
			if (GetFileAttributes(txt_filename) == INVALID_FILE_ATTRIBUTES) {
				DumpVBTxt(txt_filename, &map, orig_desc->ByteWidth, idx, stride, offset, first, count, layout, topology, call_info);
			}
		} else if (buf_type_mask & FrameAnalysisOptions::DUMP_IB) {
			dedupe_buf_filename_ib_txt(bin_filename, txt_filename, MAX_PATH, ib_fmt, offset, first, count, topology);
			FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), txt_filename);
			if (GetFileAttributes(txt_filename) == INVALID_FILE_ATTRIBUTES) {
				DumpIBTxt(txt_filename, &map, orig_desc->ByteWidth, ib_fmt, offset, first, count, topology);
			}
		} else {
			// We don't know what kind of buffer this is, so just use the generic dump routine:

			dedupe_buf_filename_txt(bin_filename, txt_filename, MAX_PATH, '?', idx, stride, offset);
			FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), txt_filename);
			if (GetFileAttributes(txt_filename) == INVALID_FILE_ATTRIBUTES) {
				DumpBufferTxt(txt_filename, &map, orig_desc->ByteWidth, '?', idx, stride, offset);
			}
		}
		link_deduplicated_files(filename.c_str(), txt_filename);
	}
	// TODO: Dump UAV, RT and SRV buffers as text taking their format,
	// offset, size, first entry and num entries into account.

	if (analyse_options & FrameAnalysisOptions::FMT_DESC) {
		filename.replace(ext, wstring::npos, L".dsc");
		wcscpy_s(bin_ext, MAX_PATH + bin_filename - bin_ext, L".dsc");
		FALogInfo(L"Dumping Buffer %ls -> %ls\n", filename.c_str(), bin_filename);

		if (GetFileAttributes(bin_filename) == INVALID_FILE_ATTRIBUTES)
			DumpDesc(orig_desc, bin_filename);
		link_deduplicated_files(filename.c_str(), bin_filename);
	}

out_unmap:
	GetDumpingContext()->Unmap(staging, 0);
}

void FrameAnalysisContext::DumpBuffer(ID3D11Buffer *buffer, wchar_t *filename,
		FrameAnalysisOptions buf_type_mask, int idx, DXGI_FORMAT ib_fmt,
		UINT stride, UINT offset, UINT first, UINT count, xxmi::d3d11::D3D11InputLayout *layout,
		D3D11_PRIMITIVE_TOPOLOGY topology, DrawCallInfo *call_info,
		ID3D11Buffer **staged_ib_ret, ID3D11Buffer *staged_ib_for_vb, UINT ib_off_for_vb)
{
	D3D11_BUFFER_DESC desc, orig_desc;
	ID3D11Buffer *staging = nullptr;
	HRESULT hr;

	// Process key inputs to allow user to abort long running frame analysis sessions (this case is specifically for dump_vb and dump_ib which bypasses DumpResource()):
	DispatchInputEvents(GetD3D11Device());
	if (!G->analysis.analyse_frame)
		return;

	buffer->GetDesc(&desc);
	memcpy(&orig_desc, &desc, sizeof(D3D11_BUFFER_DESC));

	desc.Usage = D3D11_USAGE_STAGING;
	desc.BindFlags = 0;
	desc.MiscFlags = 0;
	desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

	LockResourceCreationMode();
	hr = GetD3D11Device()->GetPassThroughOrigDevice1()->CreateBuffer(&desc, nullptr, &staging);
	UnlockResourceCreationMode();
	if (FAILED(hr)) {
		FALogErr(L"DumpBuffer failed to create staging buffer: 0x%x\n", hr);
		return;
	}

	GetDumpingContext()->CopyResource(staging, buffer);

	if (!DeferDumpBuffer(staging, &orig_desc, filename, buf_type_mask, idx, ib_fmt, stride, offset, first, count, layout, topology, call_info, staged_ib_for_vb, ib_off_for_vb))
		DumpBufferImmediateCtx(staging, &orig_desc, filename, buf_type_mask, idx, ib_fmt, stride, offset, first, count, layout, topology, call_info, staged_ib_for_vb, ib_off_for_vb);

	// We can return the staged index buffer for later use when dumping the vertex buffers as text,
	// to determine the maximum vertex count:
	if (staged_ib_ret) {
		*staged_ib_ret = staging;
		staging->AddRef();
	}

	staging->Release();
}

void FrameAnalysisContext::DumpResource(ID3D11Resource *resource, wchar_t *filename,
		FrameAnalysisOptions buf_type_mask, int idx, DXGI_FORMAT format,
		UINT stride, UINT offset)
{
	D3D11_RESOURCE_DIMENSION dim;

	// Process key inputs to allow user to abort long running frame analysis sessions:
	DispatchInputEvents(GetD3D11Device());
	if (!G->analysis.analyse_frame)
		return;

	resource->GetType(&dim);

	switch (dim) {
		case D3D11_RESOURCE_DIMENSION_BUFFER:
			if (analyse_options & FrameAnalysisOptions::FMT_BUF_MASK)
				DumpBuffer((ID3D11Buffer*)resource, filename, buf_type_mask, idx, format, stride, offset,
						0, 0, nullptr, D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED, nullptr, nullptr, nullptr, 0);
			else
				FALogInfo(L"Skipped dumping Buffer (No buffer formats enabled): %ls\n", filename);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE1D:
			FALogInfo(L"Skipped dumping Texture1D: %ls\n", filename);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE2D:
			if (analyse_options & FrameAnalysisOptions::FMT_2D_MASK) {
				if (analyse_options & FrameAnalysisOptions::MONO)
					Dump2DResource((ID3D11Texture2D*)resource, filename, nullptr, format);
			} else
				FALogInfo(L"Skipped dumping Texture2D (No Texture2D formats enabled): %ls\n", filename);
			break;
		case D3D11_RESOURCE_DIMENSION_TEXTURE3D:
			FALogInfo(L"Skipped dumping Texture3D: %ls\n", filename);
			break;
		default:
			FALogInfo(L"Skipped dumping resource of unknown type %i: %ls\n", dim, filename);
			break;
	}
}
