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

// Flag introduced in Windows 10 Fall Creators Update Someone was clearly on crack when they decided this flag was necessary
#ifndef SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE
#define SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE 0x2
#endif

static BOOL CreateDeferredFADirectory(LPCWSTR path)
{
	DWORD err;

	// Deferred contexts don't have an opportunity to create their dumps directory earlier, so do so now:

	if (!CreateDirectoryEnsuringAccess(path)) {
		err = GetLastError();
		if (err != ERROR_ALREADY_EXISTS) {
			LogInfoW(L"Error creating deferred frame analysis directory: %i\n", err);
			return FALSE;
		}
	}

	return TRUE;
}

void FrameAnalysisContext::get_deduped_dir(wchar_t *path, size_t size)
{
	if (analyse_options & FrameAnalysisOptions::SHARE_DEDUPED) {
		if (!GetModuleFileName(migoto_handle, path, (DWORD)size))
			return;
		wcsrchr(path, L'\\')[1] = 0;
		wcscat_s(path, size, L"FrameAnalysisDeduped");
	} else {
		_snwprintf_s(path, size, size, L"%ls\\deduped", G->analysis.ANALYSIS_PATH);
	}

	CreateDirectoryEnsuringAccess(path);
}

HRESULT FrameAnalysisContext::FrameAnalysisFilename(wchar_t *filename, size_t size, bool compute,
		const wchar_t *reg, char shader_type, int idx, ID3D11Resource *handle, uint32_t override_hash)
{
	struct ResourceHashInfo *info;
	uint32_t hash, orig_hash;
	wchar_t *pos;
	size_t rem;
	HRESULT hr;

	StringCchPrintfExW(filename, size, &pos, &rem, 0, L"%ls\\", G->analysis.ANALYSIS_PATH);
	if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED) {
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"ctx-0x%p\\", this);
		if (!CreateDeferredFADirectory(filename))
			return E_FAIL;
	}

	if (!(analyse_options & FrameAnalysisOptions::FILENAME_REG)) {
		// We don't allow hold to be changed mid-frame due to potential for filename conflicts, so use def_analyse_options:
		if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%i.", G->analysis.analyse_frame_no);
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%06i-", draw_call);
	}

	if (shader_type)
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%cs-", shader_type);

	StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%ls", reg);
	if (idx != -1)
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%i", idx);

	if (analyse_options & FrameAnalysisOptions::FILENAME_REG) {
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-");
		// We don't allow hold to be changed mid-frame due to potential for filename conflicts, so use def_analyse_options:
		if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%i.", G->analysis.analyse_frame_no);
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%06i", draw_call);
	}

	EnterCriticalSectionPretty(&G->locks.mResourcesLock);
	try {
		// If override_hash is provided (e.g. region hash for VB/IB, use it as the display hash so the dumped filename matches exactly what the hunting overlay shows and what must be placed in the ini [TextureOverride] hash.
		// Fall back to the resource's stored base hash when no override is given.
		if (override_hash) {
			hash = override_hash;
			orig_hash = G->resources_d3d11.mResources.at(handle).orig_hash;
		}
		else {
			hash = G->resources_d3d11.mResources.at(handle).hash;
			orig_hash = G->resources_d3d11.mResources.at(handle).orig_hash;
		}
	} catch (std::out_of_range) {
		hash = orig_hash = 0;
	}
	LeaveCriticalSection(&G->locks.mResourcesLock);

	if (hash) {
		try {
			info = &G->resources_d3d11.mResourceInfo.at(orig_hash);
			if (info->hash_contaminated) {
				StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"=!");
				if (!info->map_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"M");
				if (!info->update_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"U");
				if (!info->copy_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"C");
				if (!info->region_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"S");
				StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"!");
			}
		} catch (std::out_of_range) {}

		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"=%08x", hash);

		if (hash != orig_hash)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"(%08x)", orig_hash);
	}
	if (analyse_options & FrameAnalysisOptions::FILENAME_HANDLE)
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"@%p", handle);

	if (compute) {
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-cs=%016I64x", mCurrentComputeShader);
	} else {
		if (mCurrentVertexShader)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-vs=%016I64x", mCurrentVertexShader);
		if (mCurrentHullShader)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-hs=%016I64x", mCurrentHullShader);
		if (mCurrentDomainShader)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-ds=%016I64x", mCurrentDomainShader);
		if (mCurrentGeometryShader)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-gs=%016I64x", mCurrentGeometryShader);
		if (mCurrentPixelShader)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"-ps=%016I64x", mCurrentPixelShader);
	}

	hr = StringCchPrintfW(pos, rem, L".XXX");
	if (FAILED(hr)) {
		FALogErr(L"Failed to create filename: 0x%x\n", hr);
		// Could create a shorter filename without hashes if this becomes a problem in practice
	}

	return hr;
}

HRESULT FrameAnalysisContext::FrameAnalysisFilenameResource(wchar_t *filename, size_t size, const wchar_t *type, ID3D11Resource *handle, bool force_filename_handle)
{
	struct ResourceHashInfo *info;
	uint32_t hash, orig_hash;
	wchar_t *pos;
	size_t rem;
	HRESULT hr;

	StringCchPrintfExW(filename, size, &pos, &rem, 0, L"%ls\\", G->analysis.ANALYSIS_PATH);
	if (GetPassThroughOrigContext1()->GetType() == D3D11_DEVICE_CONTEXT_DEFERRED) {
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"ctx-0x%p\\", this);
		if (!CreateDeferredFADirectory(filename))
			return E_FAIL;
	}

	// We don't allow hold to be changed mid-frame due to potential for filename conflicts, so use def_analyse_options:
	if (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%i.", G->analysis.analyse_frame_no);
	StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%06i.%i-", draw_call, non_draw_call_dump_counter);

	StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"%s", type);

	EnterCriticalSectionPretty(&G->locks.mResourcesLock);
	try {
		hash = G->resources_d3d11.mResources.at(handle).hash;
		orig_hash = G->resources_d3d11.mResources.at(handle).orig_hash;
	} catch (std::out_of_range) {
		hash = orig_hash = 0;
	}
	LeaveCriticalSection(&G->locks.mResourcesLock);

	if (hash) {
		try {
			info = &G->resources_d3d11.mResourceInfo.at(orig_hash);
			if (info->hash_contaminated) {
				StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"=!");
				if (!info->map_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"M");
				if (!info->update_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"U");
				if (!info->copy_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"C");
				if (!info->region_contamination.empty())
					StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"S");
				StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"!");
			}
		} catch (std::out_of_range) {}

		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"=%08x", hash);

		if (hash != orig_hash)
			StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"(%08x)", orig_hash);
	}

	// Always do this for update/unmap resource dumps since hashes are likely to clash:
	if (force_filename_handle || (analyse_options & FrameAnalysisOptions::FILENAME_HANDLE))
		StringCchPrintfExW(pos, rem, &pos, &rem, 0, L"@%p", handle);

	hr = StringCchPrintfW(pos, rem, L".XXX");
	if (FAILED(hr))
		FALogErr(L"Failed to create filename: 0x%x\n", hr);

	return hr;
}

const wchar_t* FrameAnalysisContext::dedupe_tex2d_filename(ID3D11Texture2D *resource,
		D3D11_TEXTURE2D_DESC *orig_desc, wchar_t *dedupe_filename,
		size_t size, const wchar_t *traditional_filename, DXGI_FORMAT format)
{
	D3D11_MAPPED_SUBRESOURCE map;
	HRESULT hr;
	uint32_t hash;
	wchar_t dedupe_dir[MAX_PATH];

	// Many of the files dumped with frame analysis are identical, and this can take a very long time and waste a lot of disk space to dump them all.
	// We employ a new strategy to minimise this by saving only unique files and hardlinking them into their traditional FA location.
	//
	// This function is responsible for finding a filename that will be unique for the given resource,
	// with its current contents (not the contents it was created with). To do this, we will re-hash the resource now.
	// If there happen to be any hash collisions in a frame analysis dump it will become misleading,
	// as the later resource will point to the earlier resource with the same hash, but I'm not expecting this to be a major problem in practice.
	//
	// We use the original description from the resource prior to being staged to try to get the best chance of matching the 3DMigoto hash for textures that have not been changed on the GPU.
	// There may still be reasons it won't if the description retrieved from DirectX doesn't match the description used to create it
	// (e.g. mip-maps being generated after creation I guess).

	hr = GetDumpingContext()->Map(resource, 0, D3D11_MAP_READ, 0, &map);
	if (FAILED(hr)) {
		FALogErr(L"Frame Analysis filename deduplication failed to map resource: 0x%x\n", hr);
		goto err;
	};

	// CalcTexture2DDataHash takes a D3D11_SUBRESOURCE_DATA*, which happens to be binary identical to a D3D11_MAPPED_SUBRESOURCE
	// (though it is not an array), so we can safely cast it.
	//
	// Now using CalcTexture2DDataHashAccurate to take the full texture into consideration when generating the hash - necessary as our legacy texture hash is very broken
	// (passable for texture filtering, but not for this) and doesn't hash anywhere near the full image,
	// so changes in the mid to lower half of the image won't affect the hash.
	hash = CalcTexture2DDataHashAccurate(orig_desc, (D3D11_SUBRESOURCE_DATA*)&map);
	hash = CalcTexture2DDescHash(hash, orig_desc);

	GetDumpingContext()->Unmap(resource, 0);

	if (format == DXGI_FORMAT_UNKNOWN)
		format = orig_desc->Format;

	get_deduped_dir(dedupe_dir, MAX_PATH);
	_snwprintf_s(dedupe_filename, size, size, L"%ls\\%08x-%S.XXX", dedupe_dir, hash, TexFormatStr(format));

	return dedupe_filename;
err:
	return traditional_filename;
}

void FrameAnalysisContext::dedupe_buf_filename(ID3D11Buffer *resource,
		D3D11_BUFFER_DESC *orig_desc, D3D11_MAPPED_SUBRESOURCE *map,
		wchar_t *dedupe_filename, size_t size)
{
	wchar_t dedupe_dir[MAX_PATH];
	uint32_t hash;

	// Many of the files dumped with frame analysis are identical, and this can take a very long time and waste a lot of disk space to dump them all.
	// We employ a new strategy to minimise this by saving only unique files and hardlinking them into their traditional FA location.
	//
	// This function is responsible for finding a filename that will be unique for the given resource,
	// with its current contents (not the contents it was created with). To do this, we will re-hash the resource now.
	// If there happen to be any hash collisions in a frame analysis dump it will become misleading,
	// as the later resource will point to the earlier resource with the same hash, but I'm not expecting this to be a major problem in practice.
	//
	// We use the original description from the resource prior to being staged to try to get the best chance of matching the 3DMigoto hash for textures that have not been changed on the GPU.
	// There may still be reasons it won't if the description retrieved from DirectX doesn't match the description used to create it
	// (e.g. unused fields for a given buffer type being zeroed out).

	hash = crc32c_hw(0, map->pData, orig_desc->ByteWidth);
	hash = crc32c_hw(hash, orig_desc, sizeof(D3D11_BUFFER_DESC));

	get_deduped_dir(dedupe_dir, MAX_PATH);
	_snwprintf_s(dedupe_filename, size, size, L"%ls\\%08x.XXX", dedupe_dir, hash);
}

void FrameAnalysisContext::rotate_deduped_file(const wchar_t *dedupe_filename)
{
	wchar_t rotated_filename[MAX_PATH];
	unsigned rotate;
	size_t ext_pos;
	const wchar_t *ext;

	ext = wcsrchr(dedupe_filename, L'.');
	if (ext) {
		ext_pos = ext - dedupe_filename;
	} else {
		ext_pos = wcslen(dedupe_filename);
		ext = L"";
	}

	for (rotate = 1; rotate; rotate++) {
		swprintf_s(rotated_filename, MAX_PATH,
				L"%.*s.%d%s", (int)ext_pos, dedupe_filename, rotate, ext);

		if (GetFileAttributes(rotated_filename) == INVALID_FILE_ATTRIBUTES) {
			// Move the base file to have the rotated filename, then copy it back to the original filename.
			// That way code creating the link doesn't have to know about this rotation, and we only deal with it when we hit the too many hard links error:
			// xxxxxxx.xxx - n hard links xxxxxxx.1.xxx - max 1023 hard links xxxxxxx.2.xxx - max 1023 hard links etc.
			FALogInfo(L"Max hard links exceeded, rotating deduped file: %ls\n", rotated_filename);
			MoveFile(dedupe_filename, rotated_filename);
			CopyFile(rotated_filename, dedupe_filename, TRUE);
			return;
		}
	}
}

void FrameAnalysisContext::rotate_when_nearing_hard_link_limit(const wchar_t *dedupe_filename)
{
	HANDLE f;
	BY_HANDLE_FILE_INFORMATION info;

	// Waiting until we hit the hard link limit before rotating a file can result in certin other applications having difficulty if they perform some operation by using a temporary hard link,
	// such as happens when moving files from one directory to another with cygwin, so this function aims to leave one free link for each file.
	// I'm not sure how to query the actual max hard links available at a given path, so for now this assumes the limit is 1024
	// (NTFS). We will also keep the error path for rotating when actually hitting the limit to handle any cases where the limit may be lower for some reason.

	f = CreateFile(dedupe_filename, GENERIC_READ, FILE_SHARE_READ |
			FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
			OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return;

	if (GetFileInformationByHandle(f, &info)) {
		if (info.nNumberOfLinks >= 1023)
			rotate_deduped_file(dedupe_filename);
	}

	CloseHandle(f);
}

static bool create_shortcut(const wchar_t *filename, const wchar_t *dedupe_filename)
{
	IShellLink *psl;
	IPersistFile *ppf;
	wchar_t lnk_path[MAX_PATH];

	EnsureCOM();

	// https://msdn.microsoft.com/en-us/library/aa969393.aspx#Shellink_Creating_Shortcut
	HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLink, (LPVOID*)&psl);
	if (SUCCEEDED(hr)) {
		psl->SetPath(dedupe_filename);
		hr = psl->QueryInterface(IID_IPersistFile, (LPVOID*)&ppf);
		if (SUCCEEDED(hr)) {
			swprintf_s(lnk_path, MAX_PATH, L"%s.lnk", filename);
			hr = ppf->Save(lnk_path, TRUE);
			ppf->Release();
		}
		psl->Release();
	}

	return SUCCEEDED(hr);
}

void FrameAnalysisContext::link_deduplicated_files(const wchar_t *filename, const wchar_t *dedupe_filename)
{
	wchar_t relative_path[MAX_PATH] = {0};

	// Bail if source didn't get created:
	if (GetFileAttributes(dedupe_filename) == INVALID_FILE_ATTRIBUTES)
		return;

	// Bail if destination already exists:
	if (GetFileAttributes(filename) != INVALID_FILE_ATTRIBUTES)
		return;

	if (analyse_options & FrameAnalysisOptions::SYMLINK) {
		if (PathRelativePathTo(relative_path, filename, 0, dedupe_filename, 0)) {
			if (CreateSymbolicLink(filename, relative_path, SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE))
				return;
		}

		// May fail if developer mode is not enabled on Windows 10:
		FALogErr(L"Symlinking %ls -> %ls failed (0x%u), trying hard link\n",
				filename, relative_path, GetLastError());
	}

	rotate_when_nearing_hard_link_limit(dedupe_filename);
	if (CreateHardLink(filename, dedupe_filename, nullptr))
		return;
	if (GetLastError() == ERROR_TOO_MANY_LINKS) {
		rotate_deduped_file(dedupe_filename);
		if (CreateHardLink(filename, dedupe_filename, nullptr))
			return;
	}

	// Hard links may fail e.g. if running the game off a FAT32 partition:
	LogDebug("Hard linking %S -> %S failed (0x%u), trying windows shortcut\n",
			filename, dedupe_filename, GetLastError());

	if (create_shortcut(filename, dedupe_filename))
		return;

	LogDebug("Creating shortcut %S -> %S failed. Cannot deduplicate file, moving back.\n",
			filename, dedupe_filename);

	if (MoveFile(dedupe_filename, filename))
		return;

	FALogErr(L"All attempts to link deduplicated file failed, giving up: %ls -> %ls\n",
			filename, dedupe_filename);
}
