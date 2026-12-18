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

//--------------------------------------------------------------------------------------------------

// This is pretty heavyweight obviously, so it is only being done during Mark operations.
// Todo: another copy/paste job, we really need some subroutines, utility library.

static string Decompile(ID3DBlob *pShaderByteCode, string *asmText)
{
	LogInfo("    creating HLSL representation.\n");

	bool patched = false;
	string shaderModel;
	bool errorOccurred = false;

	ParseParameters p;
	p.bytecode = pShaderByteCode->GetBufferPointer();
	p.bytecodeSize = pShaderByteCode->GetBufferSize();
	p.asmText = asmText->c_str();
	p.asmTextSize = asmText->size();
	p.ZeroOutput = false;
	p.G = &G->runtime_d3d11.decompiler_settings;
	string decompiledCode = DecompileBinaryHLSL(p, patched, shaderModel, errorOccurred);

	if (!decompiledCode.size())
	{
		LogInfo("    error while decompiling.\n");
	}

	return decompiledCode;
}

static bool WriteASM(string *asmText, string *hlslText, string *errText,
		UINT64 hash, OriginalShaderInfo shader_info, xxmi::d3d11::D3D11Device *device, wstring *tagline = nullptr)
{
	wchar_t fileName[MAX_PATH];
	wchar_t fullName[MAX_PATH];
	std::string token;
	FILE *f;

	swprintf_s(fileName, MAX_PATH, L"%016llx-%ls.txt", hash, shader_info.shaderType.c_str());
	swprintf_s(fullName, MAX_PATH, L"%ls\\%ls", G->shaders.SHADER_PATH, fileName);

	wfopen_ensuring_access(&f, fullName, L"wb");
	if (!f) {
		LogInfo("    error storing marked shader to %S\n", fullName);
		return false;
	}

	ShaderFixesIndexAdd(fullName);

	if (tagline)
		fprintf_s(f, "%S\n", tagline->c_str());

	fwrite(asmText->c_str(), 1, asmText->size(), f);

	if (hlslText && !hlslText->empty()) {
		fprintf_s(f, "\n///////////////////////////////// HLSL Code /////////////////////////////////\n");
		std::istringstream hlslTokens(*hlslText);
		while (std::getline(hlslTokens, token, '\n')) {
			if (token.empty())
				fprintf(f, "//\n");
			else
				fprintf(f, "// %s\n", token.c_str());
		}
		if (errText && !errText->empty()) {
			fprintf_s(f, "//////////////////////////////// HLSL Errors ////////////////////////////////\n");
			std::istringstream errTokens(*errText);
			while (std::getline(errTokens, token, '\n')) {
				if (token.empty())
					fprintf(f, "//\n");
				else
					fprintf(f, "// %s\n", token.c_str());
			}
		}
		fprintf_s(f, "/////////////////////////////////////////////////////////////////////////////\n");
	}

	fclose(f);

	// Lastly, reload the shader generated, to check for decompile errors, set it as the active shader code,
	// in case there are visual errors, and make it the match the code in the file.
	return ReloadShader(G->shaders.SHADER_PATH, fileName, device, nullptr);
}

// Write the decompiled text as HLSL source code to the txt file.
// Now also writing the ASM text to the bottom of the file, commented out.
// This keeps the ASM with the HLSL for reference and should be more convenient.
//
// This will not overwrite any file that is already there.
// The assumption is that the shaderByteCode that we have here is always the most up to date,
// and thus is not different than the file on disk.
// If a file was already extant in the ShaderFixes, it will be picked up at game launch as the master shaderByteCode.

static bool WriteHLSL(string *asmText, string *hlslText, string *errText,
		UINT64 hash, OriginalShaderInfo shader_info, xxmi::d3d11::D3D11Device *device, bool remove_failed)
{
	wchar_t fileName[MAX_PATH];
	wchar_t fullName[MAX_PATH];
	FILE *fw;
	bool ret;

	// Try to decompile the current byte code into HLSL:
	*hlslText = Decompile(shader_info.byteCode, asmText);
	if (hlslText->empty())
		return false;

	// We no longer check if the file exists and touch it at this point - this has been moved to the earlier shader_already_dumped() routine,
	// and that no longer modifies the file when touching it.

	swprintf_s(fileName, MAX_PATH, L"%016llx-%ls_replace.txt", hash, shader_info.shaderType.c_str());
	swprintf_s(fullName, MAX_PATH, L"%ls\\%ls", G->shaders.SHADER_PATH, fileName);
	wfopen_ensuring_access(&fw, fullName, L"wb");
	if (!fw)
	{
		LogInfoW(L"    error storing marked shader to %s\n", fullName);
		return false;
	}

	LogInfoW(L"    storing patched shader to %s\n", fullName);
	ShaderFixesIndexAdd(fullName);

	fwrite(hlslText->c_str(), 1, hlslText->size(), fw);

	fprintf_s(fw, "\n\n/*~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\n");
	fwrite(asmText->c_str(), 1, asmText->size(), fw);
	fprintf_s(fw, "\n//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~*/\n");

	fclose(fw);

	// Lastly, reload the shader generated, to check for decompile errors, set it as the active shader code,
	// in case there are visual errors, and make it the match the code in the file.
	ret = ReloadShader(G->shaders.SHADER_PATH, fileName, device, errText);

	if (!ret && remove_failed) {
		LogInfo("    removing shader that failed to reload: %S\n", fullName);
		DeleteFile(fullName);
	}

	return ret;
}

static bool check_shader_file_already_exists(wchar_t *path, bool bin)
{
	DWORD attrib;

	attrib = GetFileAttributes(path);
	if (attrib == INVALID_FILE_ATTRIBUTES)
		return false;

	WarnIfConflictingShaderExists(path);

	if (bin) {
		LogOverlayW(LOG_NOTICE, L"cached shader found, but lacks a matching .txt file: %ls\n", path);
	} else {
		LogOverlayW(LOG_INFO, L"marked shader file already exists: %ls\n", path);
		// Touch the file to make it easy to spot in explorer. We only do this for .txt files so as not to risk making a stale .bin file appear valid.
		// This no longer requires modifying the file (avoiding the annoying extra space added at the end of the file) but rather modifies the timestamp directly:
		touch_file(path);
		// To force explorer to immediately re-sort, touch the modification timestamp on the ShaderFixes directory as well:
		touch_dir(G->shaders.SHADER_PATH);
	}
	return true;
}

bool shader_already_dumped(UINT64 hash, const char *type)
{
	wchar_t path[MAX_PATH];
	int ret = 0;

	swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S_replace.txt", G->shaders.SHADER_PATH, hash, type);
	ret += check_shader_file_already_exists(path, false);
	swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S.txt", G->shaders.SHADER_PATH, hash, type);
	ret += check_shader_file_already_exists(path, false);

	if (!ret) {
		// We also check for existing .bin files, but only warn about them if there are no .txt files to avoid a second warning if caching is enabled.
		//
		// It's a bit of a policy decision as to whether these should also prevent copy on mark - we don't encourage the use of shipping .bin files without .txt files and so it may well be that most times anyone hits this code path is after deleting a .txt file but forgetting about the .bin file so maybe we could save them some hassle by dumping a new .txt file anyway...
		// but for now erring on the side of warning and leaving it to the shaderhacker rather than assuming.
		swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S_replace.bin", G->shaders.SHADER_PATH, hash, type);
		ret += check_shader_file_already_exists(path, true);
		swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S.bin", G->shaders.SHADER_PATH, hash, type);
		ret += check_shader_file_already_exists(path, true);
	}

	return !!ret;
}

// When a shader is marked by the user, we want to automatically move it to the ShaderFixes folder The universal way to do this is to keep the shaderByteCode around, and when mark happens, use that as the replacement and build code to match.  This handles all the variants of preload, cache, hlsl 
// or not, and allows creating new files on a first run.  Should be handy.

void CopyToFixes(UINT64 hash)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

	if (!device)
		return;

	bool success = false;
	const bool asm_enabled = !!(G->hunting.marking_actions & MarkingAction::ASM);
	string asmText, hlslText, errText;

	// The key of the map is the actual shader, we thus need to do a linear search to find our marked hash.
	for (pair<ID3D11DeviceChild *, OriginalShaderInfo> iter : G->shaders_d3d11.mReloadedShaders)
	{
		if (iter.second.hash == hash)
		{
			if (G->hunting.marking_actions & MarkingAction::REGEX) {
				// We don't have the patched assembly saved anywhere, and even if we did save it off while applying ShaderRegex that would only work when not loading from cache.
				// We can't really use the ShaderRegex bytecode either because that will be missing RDEF making it not all that useful to look at.
				// Instead we will disassemble the original shader now (with RDEF assuming the game didn't strip that),
				// run ShaderRegex and output that.
				asmText = BinaryToAsmText(iter.second.byteCode->GetBufferPointer(), iter.second.byteCode->GetBufferSize(), G->shaders.patch_cb_offsets);
				if (asmText.empty())
					break;
				wstring tagline(L"// MANUALLY DUMPED ");
				bool patched = false;
				try {
					// cache_result false:
					// this path re-disassembles the original shader itself,
					// so its match set is not the analysis the cache is meant to hold.
					// Saving here would overwrite a good entry - and,
					// because the match count can differ,
					// orphan the old slice in the match pool.
					// The deferred analysis path is the cache's only writer.
					patched = apply_shader_regex_groups(&asmText, iter.second.shaderType.c_str(), &iter.second.shaderModel, hash, &tagline, false);
				} catch (...) {
					LogOverlay(LOG_WARNING, "Exception while patching shader\n");
				}

				if (patched) {
					success = WriteASM(&asmText, nullptr, nullptr, hash, iter.second, device, &tagline);
					break;
				}
			}

			if (G->hunting.marking_actions & MarkingAction::HLSL) {
				// TODO: Allow the decompiler to parse the patched CB offsets
				// and move this line back to the common code path:
				asmText = BinaryToAsmText(iter.second.byteCode->GetBufferPointer(), iter.second.byteCode->GetBufferSize(), false);
				if (asmText.empty())
					break;

				// Save the decompiled text, and ASM text into the HLSL .txt source file:
				success = WriteHLSL(&asmText, &hlslText, &errText, hash, iter.second, device, asm_enabled);
				if (success)
					break;
				else if (asm_enabled)
					LogOverlay(LOG_NOTICE, "> HLSL decompilation failed. Falling back to assembly\n");
			}

			if (asm_enabled) {
				asmText = BinaryToAsmText(iter.second.byteCode->GetBufferPointer(), iter.second.byteCode->GetBufferSize(), G->shaders.patch_cb_offsets);
				if (asmText.empty())
					break;

				success = WriteASM(&asmText, &hlslText, &errText, hash, iter.second, device);
				break;
			}

			if (success) {
				// ShaderRegex may have also altered the ShaderOverride, but now we've dumped it out this would not be processed on the next config reload,
				// so revert the changes to the ShaderOverride to ensure things are consistent:
				if (unlink_shader_regex_command_lists_and_filter_index(hash))
					LogOverlay(LOG_WARNING, "NOTICE: ShaderRegex command lists were dropped from the ShaderOverride\n");
			}

			// There can be more than one in the map with the same hash, but we only need a single copy to make the hlsl file output,
			// so exit with success.
			break;
		}
	}

	if (success)
	{
		LogOverlay(LOG_INFO, "> successfully copied Marked shader to ShaderFixes\n");
	}
	else
	{
		LogOverlay(LOG_WARNING, "> FAILED to copy Marked shader to ShaderFixes\n");
		BeepFailure();
	}
}
