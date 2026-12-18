#include "Hunting.h"

#include <string>
#include <sstream>
#include <span>
#include <D3Dcompiler.h>

#include "../util.h"
#include "../../../HLSLDecompiler/DecompileHLSL.h"
#include "../../../Graphics/DirectX11/Input/input.h"
#include "../globals.h"
#include "../D3D11DispatchDevice.h"
#include "../../../Core/Hunting/HuntingBuffers.h"
#include "../../../Core/Hunting/HuntingToggles.h"
#include "../../../Core/Hunting/MarkingModeCycle.h"
#include "../../../Core/Hunting/SelectionCycle.h"
#include "../../../Core/Hunting/TuneValues.h"
#include "../../../Core/Hunting/VisitedBuffers.h"
#include "../IniHandler.h"
#include "../../../D3D_Shaders/stdafx.h"
#include "profiling.h"
#include "FrameAnalysis.h"
#include "../Shaders/ShaderRegex.h"
#include "../Shaders/ShaderFixesIndex.h"
#include "HuntingInternal.h"

// bo3b: For this routine, we have a lot of warnings in x64, from converting a size_t result into the needed DWORD type for the Write calls.  These are writing 256 byte strings, so there is never a chance that it 
//  will lose data, so rather than do anything heroic here, I'm just doing type casts on the strlen function.

DWORD castStrLen(const char* string)
{
	return (DWORD)strlen(string);
}

static void DumpUsageResourceInfo(HANDLE f, std::set<uint32_t> *hashes, const char *tag)
{
	std::set<uint32_t>::iterator orig_hash;
	std::set<uint32_t>::iterator iCopy;
	std::set<UINT>::iterator iMU;
	CopySubresourceRegionContaminationMap::iterator iRegion;
	CopySubresourceRegionContaminationMap::key_type kRegion;
	CopySubresourceRegionContamination *region;

	uint32_t srcHash;
	UINT SrcIdx, SrcMip, DstIdx, DstMip;
	struct ResourceHashInfo *info;
	char buf[256];
	DWORD written; // Really? A >required< "optional" paramter that we don't care about?
	bool nl;

	for (orig_hash = hashes->begin(); orig_hash != hashes->end(); orig_hash++) {
		try {
			info = &G->resources_d3d11.mResourceInfo.at(*orig_hash);
		} catch (std::out_of_range) {
			continue;
		}
		_snprintf_s(buf, 256, 256, "<%s orig_hash=%08lx ", tag, *orig_hash);
		WriteFile(f, buf, castStrLen(buf), &written, 0);
		StrResourceDesc(buf, 256, *info);
		WriteFile(f, buf, castStrLen(buf), &written, 0);

		if (info->hash_contaminated) {
			_snprintf_s(buf, 256, 256, " hash_contaminated=true");
			WriteFile(f, buf, castStrLen(buf), &written, 0);
		}

		WriteFile(f, ">", 1, &written, 0);
		nl = false;

		for (iMU = info->update_contamination.begin(); iMU != info->update_contamination.end(); iMU++) {
			_snprintf_s(buf, 256, 256, "\n  <UpdateSubresource subresource=%u></UpdateSubresource>", *iMU);
			WriteFile(f, buf, castStrLen(buf), &written, 0);
			nl = true;
		}
		for (iMU = info->map_contamination.begin(); iMU != info->map_contamination.end(); iMU++) {
			_snprintf_s(buf, 256, 256, "\n  <CPUWrite subresource=%u></CPUWrite>", *iMU);
			WriteFile(f, buf, castStrLen(buf), &written, 0);
			nl = true;
		}
		for (iCopy = info->copy_contamination.begin(); iCopy != info->copy_contamination.end(); iCopy++) {
			_snprintf_s(buf, 256, 256, "\n  <CopiedFrom>%08lx</CopiedFrom>", *iCopy);
			WriteFile(f, buf, castStrLen(buf), &written, 0);
			nl = true;
		}
		for (iRegion = info->region_contamination.begin(); iRegion != info->region_contamination.end(); iRegion++) {
			kRegion = iRegion->first;
			region = &iRegion->second;

			srcHash = std::get<0>(kRegion);
			DstIdx = std::get<1>(kRegion);
			DstMip = std::get<2>(kRegion);
			SrcIdx = std::get<3>(kRegion);
			SrcMip = std::get<4>(kRegion);

			_snprintf_s(buf, 256, 256, "\n  <SubresourceCopiedFrom partial=");
			WriteFile(f, buf, castStrLen(buf), &written, 0);

			if (region->partial) {
				_snprintf_s(buf, 256, 256, "true");
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			} else {
				_snprintf_s(buf, 256, 256, "false");
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}

			if (DstIdx || SrcIdx) {
				_snprintf_s(buf, 256, 256, " DstIdx=%u SrcIdx=%u",
						DstIdx, SrcIdx);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}

			if (DstMip || SrcMip) {
				_snprintf_s(buf, 256, 256, " DstMip=%u SrcMip=%u",
						DstMip, SrcMip);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}

			if (region->DstX || region->DstY || region->DstZ) {
				_snprintf_s(buf, 256, 256, " DstX=%u DstY=%u DstZ=%u",
						region->DstX, region->DstY, region->DstZ);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}

			if (region->SrcBox.left || region->SrcBox.right != UINT_MAX) {
				_snprintf_s(buf, 256, 256, " SrcLeft=%u SrcRight=%u",
					region->SrcBox.left, region->SrcBox.right);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}
			if (region->SrcBox.top || region->SrcBox.bottom != UINT_MAX) {
				_snprintf_s(buf, 256, 256, " SrcTop=%u SrcBottom=%u",
					region->SrcBox.top, region->SrcBox.bottom);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}
			if (region->SrcBox.front || region->SrcBox.back != UINT_MAX) {
				_snprintf_s(buf, 256, 256, " SrcFront=%u SrcBack=%u",
					region->SrcBox.front, region->SrcBox.back);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}

			_snprintf_s(buf, 256, 256, ">%08lx</SubresourceCopiedFrom>", srcHash);
			WriteFile(f, buf, castStrLen(buf), &written, 0);

			nl = true;
		}

		if (nl)
			WriteFile(f, "\n", castStrLen("\n"), &written, 0);

		_snprintf_s(buf, 256, 256, "</%s>\n", tag);
		WriteFile(f, buf, castStrLen(buf), &written, 0);
	}
}

static void DumpUsageRegister(HANDLE f, const char *tag, int id, const ResourceSnapshot &info)
{
	char buf[256];
	DWORD written;

	sprintf(buf, "  <%s", tag);
	WriteFile(f, buf, castStrLen(buf), &written, 0);

	if (id != -1) {
		sprintf(buf, " id=%d", id);
		WriteFile(f, buf, castStrLen(buf), &written, 0);
	}

	sprintf(buf, " handle=%p", info.handle);
	WriteFile(f, buf, castStrLen(buf), &written, 0);

	if (info.orig_hash != info.hash) {
		sprintf(buf, " orig_hash=%08lx", info.orig_hash);
		WriteFile(f, buf, castStrLen(buf), &written, 0);
	}

	try {
		if (G->resources_d3d11.mResourceInfo.at(info.orig_hash).hash_contaminated) {
			sprintf(buf, " hash_contaminated=true");
			WriteFile(f, buf, castStrLen(buf), &written, 0);
		}
	} catch (std::out_of_range) {
	}

	sprintf(buf, ">%08lx</%s>\n", info.hash, tag);
	WriteFile(f, buf, castStrLen(buf), &written, 0);
}

static void DumpShaderUsageInfo(HANDLE f, std::map<UINT64, ShaderInfoData> *info_map, const char *tag)
{
	std::map<UINT64, ShaderInfoData>::iterator i;
	std::set<UINT64>::iterator j;
	std::map<int, std::set<ResourceSnapshot>>::const_iterator k;
	std::set<ResourceSnapshot>::const_iterator o;
	std::vector<std::set<ResourceSnapshot>>::iterator m;
	std::set<ResourceSnapshot>::iterator n;
	char buf[256];
	DWORD written;
	int pos;

	for (i = info_map->begin(); i != info_map->end(); ++i) {
		sprintf(buf, "<%s hash=\"%016llx\">\n", tag, i->first);
		WriteFile(f, buf, castStrLen(buf), &written, 0);

		// Does not apply to compute shaders:
		if (!i->second.PeerShaders.empty()) {
			const char *PEER_HEADER = "  <PeerShaders>";
			WriteFile(f, PEER_HEADER, castStrLen(PEER_HEADER), &written, 0);

			for (j = i->second.PeerShaders.begin(); j != i->second.PeerShaders.end(); ++j) {
				sprintf(buf, "%016llx ", *j);
				WriteFile(f, buf, castStrLen(buf), &written, 0);
			}
			const char *REG_HEADER = "</PeerShaders>\n";
			WriteFile(f, REG_HEADER, castStrLen(REG_HEADER), &written, 0);
		}

		for (k = i->second.ResourceRegisters.begin(); k != i->second.ResourceRegisters.end(); ++k) {
			for (o = k->second.begin(); o != k->second.end(); o++)
				DumpUsageRegister(f, "Register", k->first, *o);
		}

		// Only applies to pixel shaders:
		for (m = i->second.RenderTargets.begin(), pos = 0; m != i->second.RenderTargets.end(); m++, pos++) {
			for (o = (*m).begin(); o != (*m).end(); o++)
				DumpUsageRegister(f, "RenderTarget", pos, *o);
		}

		// Only applies to pixel shaders:
		for (n = i->second.DepthTargets.begin(); n != i->second.DepthTargets.end(); n++) {
			DumpUsageRegister(f, "DepthTarget", -1, *n);
		}

		// Applies to pixel and compute shaders:
		for (k = i->second.UAVs.begin(); k != i->second.UAVs.end(); ++k) {
			for (o = k->second.begin(); o != k->second.end(); o++)
				DumpUsageRegister(f, "UAV", k->first, *o);
		}

		sprintf(buf, "</%s>\n", tag);
		WriteFile(f, buf, castStrLen(buf), &written, 0);
	}
}

// Expects the caller to have entered the critical section.
void DumpUsage(wchar_t *dir)
{
	wchar_t path[MAX_PATH];
	if (dir) {
		wcscpy(path, dir);
		wcscat(path, L"\\");
	} else {
		if (!GetModuleFileName(migoto_handle, path, MAX_PATH))
			return;
		wcsrchr(path, L'\\')[1] = 0;
	}
	wcscat(path, L"ShaderUsage.txt");
	HANDLE f = CreateFile(path, GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		LogInfo("Error dumping ShaderUsage.txt\n");
		return;
	}

	DumpShaderUsageInfo(f, &G->shaders_d3d11.mVertexShaderInfo, "VertexShader");
	DumpShaderUsageInfo(f, &G->shaders_d3d11.mHullShaderInfo, "HullShader");
	DumpShaderUsageInfo(f, &G->shaders_d3d11.mDomainShaderInfo, "DomainShader");
	DumpShaderUsageInfo(f, &G->shaders_d3d11.mGeometryShaderInfo, "GeometryShader");
	DumpShaderUsageInfo(f, &G->shaders_d3d11.mPixelShaderInfo, "PixelShader");
	DumpShaderUsageInfo(f, &G->shaders_d3d11.mComputeShaderInfo, "ComputeShader");

	DumpUsageResourceInfo(f, &G->resources.mRenderTargetInfo, "RenderTarget");
	DumpUsageResourceInfo(f, &G->resources.mDepthTargetInfo, "DepthTarget");
	DumpUsageResourceInfo(f, &G->resources.mUnorderedAccessInfo, "UAV");
	DumpUsageResourceInfo(f, &G->resources.mShaderResourceInfo, "Register");
	DumpUsageResourceInfo(f, &G->resources.mCopiedResourceInfo, "CopySource");
	CloseHandle(f);
}
