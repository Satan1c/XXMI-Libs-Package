#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include <algorithm>
#include <memory>
#include <set>
#include <string>
#include <sstream>
#include <optional>
#include <span>
#include <D3Dcompiler.h>
#include "Graphics/DirectX11/util.h"
#include "HLSLDecompiler/DecompileHLSL.h"
#include "Graphics/DirectX11/Input/input.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Core/Hunting/HuntingActions.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "D3D_Shaders/stdafx.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/FrameAnalysis.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include "Graphics/DirectX11/Shaders/ShaderIncludeFiles.h"
#include "Core/Text.h"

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
		const UINT64 hash, const OriginalShaderInfo shader_info, xxmi::d3d11::D3D11Device *device, const wstring *tagline = nullptr)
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
	return ReloadShader(hash, G->shaders.SHADER_PATH, fileName, device, nullptr);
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
		const UINT64 hash, const OriginalShaderInfo shader_info, xxmi::d3d11::D3D11Device *device, const bool remove_failed)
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
	ret = ReloadShader(hash, G->shaders.SHADER_PATH, fileName, device, errText);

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
		// Touch the file to make it easy to spot in explorer.
		// We only do this for .txt files so as not to risk making a stale .bin file appear valid.
		// This no longer requires modifying the file (avoiding the annoying extra space added at the end of the file) but rather modifies the timestamp directly:
		touch_file(path);
		// To force explorer to immediately re-sort,
		// touch the modification timestamp on the ShaderFixes directory as well:
		touch_dir(G->shaders.SHADER_PATH);
	}
	return true;
}

bool shader_already_dumped(const UINT64 hash, const char *type)
{
	wchar_t path[MAX_PATH];
	int ret = 0;

	if (!G->shaders.SHADER_PATH[0])
		return false;

	swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S_replace.txt", G->shaders.SHADER_PATH, hash, type);
	ret += check_shader_file_already_exists(path, false);
	swprintf_s(path, MAX_PATH, L"%s\\%016llx-%S.txt", G->shaders.SHADER_PATH, hash, type);
	ret += check_shader_file_already_exists(path, false);

	if (!ret) {
		// We also check for existing .bin files,
		// but only warn about them if there are no .txt files to avoid a second warning if caching is enabled.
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

// What the dump steps pass on to each other:
// a failed HLSL decompilation leaves its text for the assembly fallback.
struct ShaderDumpText
{
	string asmText, hlslText, errText;
};

// Each dump step returns nothing to move on to the next step,
// or the final result of copying the shader.
static std::optional<bool> copy_regex_patched_asm(ShaderDumpText &text, const UINT64 hash, const OriginalShaderInfo &info, xxmi::d3d11::D3D11Device *device)
{
	// We don't have the patched assembly saved anywhere,
	// and even if we did save it off while applying ShaderRegex that would only work when not loading from cache.
	// We can't really use the ShaderRegex bytecode either,
	// because that will be missing RDEF making it not all that useful to look at.
	// Instead we will disassemble the original shader now (with RDEF assuming the game didn't strip that),
	// run ShaderRegex and output that.
	text.asmText = BinaryToAsmText(info.byteCode->GetBufferPointer(), info.byteCode->GetBufferSize(), G->shaders.patch_cb_offsets);
	if (text.asmText.empty())
		return false;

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
		patched = apply_shader_regex_groups(&text.asmText, info.shaderType.c_str(), &info.shaderModel, hash, &tagline, false);
	} catch (...) {
		LogOverlay(LOG_WARNING, "Exception while patching shader\n");
	}

	if (!patched)
		return std::nullopt;

	return WriteASM(&text.asmText, nullptr, nullptr, hash, info, device, &tagline);
}

static std::optional<bool> copy_decompiled_hlsl(ShaderDumpText &text, const UINT64 hash, const OriginalShaderInfo &info, xxmi::d3d11::D3D11Device *device, const bool asm_enabled)
{
	// TODO: Allow the decompiler to parse the patched CB offsets
	// and move this line back to the common code path:
	text.asmText = BinaryToAsmText(info.byteCode->GetBufferPointer(), info.byteCode->GetBufferSize(), false);
	if (text.asmText.empty())
		return false;

	// Save the decompiled text, and ASM text into the HLSL .txt source file:
	if (WriteHLSL(&text.asmText, &text.hlslText, &text.errText, hash, info, device, asm_enabled))
		return true;

	if (asm_enabled)
		LogOverlay(LOG_NOTICE, "> HLSL decompilation failed. Falling back to assembly\n");

	return std::nullopt;
}

static bool copy_shader_to_fixes(const UINT64 hash, const OriginalShaderInfo &info, xxmi::d3d11::D3D11Device *device)
{
	const bool asm_enabled = !!(G->hunting.marking_actions & MarkingAction::ASM);
	ShaderDumpText text;

	if (G->hunting.marking_actions & MarkingAction::REGEX) {
		if (const std::optional<bool> result = copy_regex_patched_asm(text, hash, info, device))
			return *result;
	}

	if (G->hunting.marking_actions & MarkingAction::HLSL) {
		if (const std::optional<bool> result = copy_decompiled_hlsl(text, hash, info, device, asm_enabled))
			return *result;
	}

	if (!asm_enabled)
		return false;

	text.asmText = BinaryToAsmText(info.byteCode->GetBufferPointer(), info.byteCode->GetBufferSize(), G->shaders.patch_cb_offsets);
	if (text.asmText.empty())
		return false;

	return WriteASM(&text.asmText, &text.hlslText, &text.errText, hash, info, device);
}

void CopyToFixes(const UINT64 hash)
{
	if (!G->shaders.SHADER_PATH[0]) {
		LogOverlay(LOG_WARNING, "> override_directory is not set in [Rendering], so the marked shader is not saved\n");
		BeepFailure();
		return;
	}

	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

	if (!device)
		return;

	bool success = false;

	// The key of the map is the actual shader, we thus need to do a linear search to find our marked hash.
	for (const auto &iter : G->shaders_d3d11.mReloadedShaders)
	{
		if (iter.second.hash != hash)
			continue;

		// There can be more than one in the map with the same hash,
		// but we only need a single copy to make the hlsl file output.
		// Reloading the saved file can erase this entry and release its bytecode, so work on a copy.
		const OriginalShaderInfo info = iter.second;
		const Microsoft::WRL::ComPtr<ID3DBlob> byteCode(info.byteCode);

		success = copy_shader_to_fixes(hash, info, device);
		break;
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

// ///////////////////////////////////////////////////////////////////////////// Custom #include handler used to track which shaders need to be reloaded after an included file is modified.
// Doco for the ID3DInclude interface:
//
//   https://docs.microsoft.com/en-us/windows/desktop/api/d3dcommon/nn-d3dcommon-id3dinclude https://docs.microsoft.com/en-us/windows/desktop/direct3d11/d3d11-graphics-programming-guide-effects-compile#searching-for-include-files https://docs.microsoft.com/en-us/windows/desktop/api/d3dcompiler/nf-d3dcompiler-d3dcompile

MigotoIncludeHandler::MigotoIncludeHandler(const char *path)
{
	LogDebug("      MigotoIncludeHandler %p for \"%s\"\n", this, path);
	push_dir(path);
}

// This tracks any directories mentioned when including files,
// so that files in those directories can include other files relative to themselves,
// rather than having to specify the include path relative to the initial source file.
// For backwards compatibility with D3D_COMPILE_STANDARD_FILE_INCLUDE this has to be enabled in the d3dx.ini
//
// The Open() and Close() calls work like a stack - if a includes b and c,
// and b includes d then we would see Open(b),
// Open(d), Close(d), Close(b), Open(c), Close(c). Therefore, by keeping this directory stack in sync with them we can ensure that we are including the correct file.
// We never see an Open or Close call for a - we have to pass the path for a into the handler separately from the D3DCompile call,
// which we do via the above constructor.
void MigotoIncludeHandler::push_dir(const char *path)
{
	// D3DCompile accepts both forward and backslashes as path separators:
	const char *dir_sep = std::max(strrchr(path, '\\'), strrchr(path, '/'));

	// May not have a path separator if including from the current working directory instead of ShaderFixes:
	if (dir_sep)
		dir_stack.push_back(string(path, dir_sep - path + 1));
	else
		dir_stack.push_back("");
}

void MigotoIncludeHandler::record_file(const std::string &path, const void *content, const size_t size)
{
	const xxmi::core::ShaderInclude file = { path, xxmi::core::fnv_64_buf(content, size) };

	// Include guards make the same file open many times:
	if (std::find(included_files.begin(), included_files.end(), file) == included_files.end())
		included_files.push_back(file);
}

STDMETHODIMP MigotoIncludeHandler::Open(D3D_INCLUDE_TYPE IncludeType, LPCSTR pFileName, LPCVOID pParentData, LPCVOID *ppData, UINT *pBytes)
{
	char *buf = nullptr;
	DWORD size, read;
	string apath;
	wstring wpath;
	HANDLE f;

	LogDebug("      MigotoIncludeHandler::Open(%p, %u, %s, %p)\n", this, IncludeType, pFileName, pParentData);

	// For backwards compatibility with D3D_COMPILE_STANDARD_FILE_INCLUDE we only search for shaders relative to the *initial* source file by default.
	// This is a bit silly, so we have a configuration option to search from the current source file instead.
	// We can't simply default to the sensible behaviour,
	// because there are some contrived scenarios where it might change behaviour,
	// e.g.
	//
	// a: #include "b/c" b/c: #include "d" Where d exists in both the root and b.
	//
	// Sensibly we would want to include "b/d",
	// but the standard include handler would include "d" from the root instead.
	// This might be contrived enough to ignore it and drop the option, but its safer to include the option.
	if (G->shaders.recursive_include)
		apath = dir_stack.back() + pFileName;
	else
		apath = dir_stack.front() + pFileName;
	wpath = utf8_to_wstring(apath);

	f = CreateFile(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE && !G->shaders.recursive_include) {
		// If the included file is not found relative to the includer D3D_COMPILE_STANDARD_FILE_INCLUDE falls back to trying to open the file from the current working directory,
		// so we do the same for backwards compatibility.
		//
		// I'm not a huge fan of this since we do not control the CWD,
		// and some games are known to use different working directories on different editions
		// (e.g. FC4 / FCPrimal Steam vs UPlay),
		// so we disallow this if recursive_include is enabled as that already disables backwards compatibility.
		apath = pFileName;
		wpath = utf8_to_wstring(apath);
		f = CreateFile(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	}
	if (f == INVALID_HANDLE_VALUE) {
		LogInfo("      Error opening included file: %s\n", apath.c_str());
		return E_FAIL;
	}

	// standard include handler doesn't seem to care which are used, so for compatibility neither do we.
	// If we ever add internal/generated headers we might consider requiring they use the system form,
	// e.g. #include <3dmigoto.h>
	switch (IncludeType) {
		case D3D_INCLUDE_LOCAL:
			LogInfo("      #include \"%s\"\n", apath.c_str());
			break;
		case D3D_INCLUDE_SYSTEM:
		default:
			LogInfo("      #include <%s>\n", apath.c_str());
			break;
	}

	size = GetFileSize(f, 0);
	buf = new char[size];

	if (!ReadFile(f, buf, size, &read, 0) || size != read) {
		LogInfo("      Error reading included file.\n");
		goto err_free;
	}
	CloseHandle(f);

	*pBytes = size;
	*ppData = buf;
	record_file(apath, buf, size);
	push_dir(apath.c_str());
	LogDebug("       -> %p\n", buf);

	return S_OK;

err_free:
	delete [] buf;
	CloseHandle(f);
	return E_FAIL;
}

STDMETHODIMP MigotoIncludeHandler::Close(LPCVOID pData)
{
	LogDebug("      MigotoIncludeHandler::Close(%p, %p)\n", this, pData);
	delete [] pData;
	dir_stack.pop_back();
	return S_OK;
}

std::string ShaderSourceName(const std::wstring &path)
{
	// The standard include handler opens files by itself, so its name stays in the locale encoding:
	if (G->shaders.recursive_include == -1)
		return xxmi::locale_narrow(path.c_str());

	// MigotoIncludeHandler decodes the directory as UTF-8, whatever the current locale is:
	return to_utf8(path);
}

static bool IncludesMayHaveChanged(const ShaderSource &source, const vector<char> &srcData)
{
	if (!source.hlsl)
		return false;

	if (source.includes.empty())
		return xxmi::core::mentions_include(std::string_view(srcData.data(), srcData.size()));

	return !ShaderIncludesUnchanged(source.includes);
}

// Compile a new shader from  HLSL text input, and report on errors if any.
// Return the binary blob of pCode to be activated with CreateVertexShader or CreatePixelShader.
// If the source has not changed from when it was loaded, skip the recompile, and return false as not an  error, but skipped.  On actual errors, return true so that we bail out.

// Compile example taken from: http://msdn.microsoft.com/en-us/library/windows/desktop/hh968107(v=vs.85).aspx

static bool RegenerateShader(const wchar_t *shaderFixPath, wchar_t *fileName, const char *shaderModel, 
	UINT64 hash, wstring shaderType, ID3DBlob *origByteCode,
	ShaderSource *source, __out wstring &headerLine, _Outptr_ ID3DBlob** pCode, string *errText)
{
	*pCode = nullptr;
	const std::wstring fullName = std::wstring(shaderFixPath) + L"\\" + fileName;

	WarnIfConflictingShaderExists(fullName.c_str());

	HANDLE f = CreateFile(fullName.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
	{
		LogInfo("    ReloadShader shader not found: %ls\n", fullName.c_str());

		return true;
	}


	const DWORD srcDataSize = GetFileSize(f, 0);
	vector<char> srcData(srcDataSize);
	DWORD readSize;
	FILETIME curFileTime;

	if (!ReadFile(f, srcData.data(), srcDataSize, &readSize, 0)
		|| !GetFileTime(f, nullptr, nullptr, &curFileTime)
		|| srcDataSize != readSize)
	{
		LogInfo("    Error reading txt file.\n");
		CloseHandle(f);

		return true;
	}
	CloseHandle(f);

	// Check file time stamp, and only recompile shaders that have been edited since they were loaded.
	// This dramatically improves the F10 reload speed.
	const bool hlsl = wcsstr(fileName, L"_replace") != nullptr;
	if (source->hlsl == hlsl && !CompareFileTime(&source->timeStamp, &curFileTime) && !IncludesMayHaveChanged(*source, srcData))
	{
		return false;
	}
	*source = {};
	source->timeStamp = curFileTime;
	source->hlsl = hlsl;

	// Now that we are sure to be reloading, let's see if it's an ASM file and assemble instead.
	ID3DBlob* pByteCode = nullptr;
	
	if (hlsl)
	{
		LogInfo("   >Replacement shader found. Re-Loading replacement HLSL code from %ls\n", fileName);
		LogInfo("    Reload source code loaded. Size = %d\n", srcDataSize);
		LogInfo("    compiling replacement HLSL code with shader model %s\n", shaderModel);

		// TODO: Add #defines for IniParams

		ID3DBlob* pErrorMsgs = nullptr;
		// Pass the real filename and use the standard include handler,
		// so that #include will work with a relative path from the shader itself.
		const string apath = ShaderSourceName(fullName);
		MigotoIncludeHandler include_handler(apath.c_str());
		const HRESULT ret = D3DCompile(srcData.data(), srcDataSize, apath.c_str(), 0,
				G->shaders.recursive_include == -1 ? D3D_COMPILE_STANDARD_FILE_INCLUDE : &include_handler,
			"main", shaderModel, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pByteCode, &pErrorMsgs);

		source->includes = include_handler.files();

		LogInfo("    compile result for replacement HLSL shader: %x\n", ret);

		if (pErrorMsgs)
		{
			LPVOID errMsg = pErrorMsgs->GetBufferPointer();
			const SIZE_T errSize = pErrorMsgs->GetBufferSize();
			LogInfo("--------------------------------------------- BEGIN ---------------------------------------------\n");
			if (FAILED(ret))
			{
				// If there are errors they go to the overlay
				LogOverlay(LOG_NOTICE, "%.*s\n", static_cast<int>(errSize), errMsg);
			}
			else if (LogFile)
			{
				// If there are only warnings they go to the log file,
				// because it's too noisy to send all these to the overlay.
				fwrite(errMsg, 1, errSize - 1, LogFile);
			}
			LogInfo("---------------------------------------------- END ----------------------------------------------\n");
			if (errText)
				*errText = string(static_cast<char*>(pErrorMsgs->GetBufferPointer()), pErrorMsgs->GetBufferSize() - 1);
			pErrorMsgs->Release();
		}

		if (FAILED(ret))
		{
			if (pByteCode)
			{
				pByteCode->Release();
				pByteCode = 0;
			}
			return true;
		}
	}
	else
	{
		LogInfo("   >Replacement shader found. Re-Loading replacement ASM code from %ls\n", fileName);
		LogInfo("    Reload source code loaded. Size = %d\n", srcDataSize);
		LogInfo("    assembling replacement ASM code with shader model %s\n", shaderModel);

		// We need original byte code unchanged, so make a copy.
		vector<byte_t> byteCode(origByteCode->GetBufferSize());
		memcpy(byteCode.data(), origByteCode->GetBufferPointer(), origByteCode->GetBufferSize());

		try
		{
			// Treat parse errors on shader reload as fatal,
			// since there should be a shaderhacker at the keyboard ready to fix their bugs.
			byteCode = AssembleFluganWithOptionalSignatureParsing(&srcData, G->shaders.assemble_signature_comments, &byteCode);
		}
		catch (const exception &e)
		{
			LogOverlay(LOG_NOTICE, "Error assembling %S: %s\n",
					fileName, e.what());
			return true;
		}

		// Since the re-assembly worked, let's make it the active shader code.
		const HRESULT ret = D3DCreateBlob(byteCode.size(), &pByteCode);
		if (SUCCEEDED(ret)) {
			memcpy(pByteCode->GetBufferPointer(), byteCode.data(), byteCode.size());
		}
		else {
			LogInfo("    *** failed to allocate new Blob for assemble.\n");
			return true;
		}
	}


	// No longer generating .bin cache shaders here.  Unnecessary complexity, and this needs
	// to be refactored to use a single shader loading code anyway.


	// For success, let's add the first line of text from the file to the OriginalShaderInfo,
	// so the ShaderHacker can edit the line and reload and have it live.
	headerLine = utf8_first_line_to_wstring(std::span<const char>(srcData.data(), srcData.size()));

	// pCode on return == nullptr for error cases, valid if made it this far.
	*pCode = pByteCode;

	return true;
}

static HRESULT CreateReplacement(xxmi::d3d11::D3D11Device *device, const wstring &shaderType, const void *code, const SIZE_T codeSize,
	ID3D11ClassLinkage *classLinkage, ID3D11DeviceChild **replacement)
{
	// This needs to call the real CreateVertexShader, not our wrapped version
	auto *orig = device->GetPassThroughOrigDevice1();

	if (shaderType == L"vs")
		return orig->CreateVertexShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11VertexShader**>(replacement));
	if (shaderType == L"ps")
		return orig->CreatePixelShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11PixelShader**>(replacement));
	if (shaderType == L"cs")
		return orig->CreateComputeShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11ComputeShader**>(replacement));
	if (shaderType == L"gs")
		return orig->CreateGeometryShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11GeometryShader**>(replacement));
	if (shaderType == L"hs")
		return orig->CreateHullShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11HullShader**>(replacement));
	if (shaderType == L"ds")
		return orig->CreateDomainShader(code, codeSize, classLinkage, reinterpret_cast<ID3D11DomainShader**>(replacement));

	return E_FAIL;
}

// Installing a replacement can erase entries of mReloadedShaders, including the one being replaced:
// callers loop over this list and look each entry up again.
static vector<ID3D11DeviceChild *> ShadersWithHash(const UINT64 hash)
{
	vector<ID3D11DeviceChild *> shaders;

	for (const auto &[shader, info] : G->shaders_d3d11.mReloadedShaders) {
		if (info.hash == hash)
			shaders.push_back(shader);
	}

	return shaders;
}

// The caller must hold G->locks.mCriticalSection.
static bool InstallReplacement(xxmi::d3d11::D3D11Device *device, ID3D11DeviceChild *oldShader, const void *code, const SIZE_T codeSize,
	const ShaderSource &source, const wstring &headerLine)
{
	const OriginalShaderInfo &old = G->shaders_d3d11.mReloadedShaders[oldShader];
	ID3D11DeviceChild *replacement = nullptr;

	if (FAILED(CreateReplacement(device, old.shaderType, code, codeSize, old.linkage, &replacement)))
		return false;

	CleanupShaderMaps(replacement);

	const ShaderReloadMap::iterator entry = lookup_reloaded_shader(oldShader);
	if (entry == G->shaders_d3d11.mReloadedShaders.end()) {
		// The game had released oldShader and the replacement got its address: nothing is left to replace.
		replacement->Release();
		return true;
	}

	OriginalShaderInfo &info = entry->second;

	// Update timestamp, since we have an edited file.
	info.source = source;
	info.infoText = headerLine;

	// If we have an older reloaded shader, let's release it to avoid a memory leak.  This only happens after 1st reload.
	// New shader is loaded on GPU and ready to be used as override in VSSetShader or PSSetShader
	if (info.replacement != nullptr)
		info.replacement->Release();
	info.replacement = replacement;

	// We do *not* replace the byteCode in the ReloadedShaders map,
	// since that is used in future CopyToFixes and ShaderRegex,
	// which needs the original bytecode - this was the cause of our duplicate StereoParams bug.

	// Any shaders that we load from disk are no longer candidates for auto patching:
	info.deferred_replacement_candidate = false;

	return true;
}

// Strategy: When the user hits F10 as the reload key, we want to reload all of the hand-patched shaders in the ShaderFixes folder, and make them live in game.  That will allow the user to test out fixes on the 
//	HLSL .txt files and do live experiments with fixes.  This makes it easier to figure things out.
//	To do that, we need to patch what is being sent to VSSetShader and PSSetShader, as they get activated in game.  Since the original shader is already on the GPU from CreateVertexShader and CreatePixelShader,
//	we need to override it on the fly. We cannot change what the game originally sent as the shader request,
//	nor their storage location, because we cannot guarantee that they didn't make a copy and use it.
//	So, the item to go on is the ID3D11VertexShader* that the game received back from CreateVertexShader and will thus use to activate it with VSSetShader.
//	To do the override, we've made a new Map that maps the original ID3D11VertexShader* to the new one,
//	and in VSSetShader, we will look for a map match, and if we find it,
//	we'll apply the override of the newly loaded shader.
//	Here in ReloadShader, we need to set up to make that possible,
//	by filling in the mReloadedVertexShaders map with <old,new>. In this spot,
//	we have been notified by the user via F10 or whatever input that they want the shaders reloaded.
//	We need to take each shader hlsl.txt file, recompile it,
//	call CreateVertexShader on it to make it available in the GPU,
//	and save the new ID3D11VertexShader* in our <old,new> map.
//	We get the old ID3D11VertexShader* reference by looking that up in the complete mVertexShaders map,
//	by using the hash number we can get from the file name itself.
//	Notably, if the user does multiple iterations, we'll still only use the same number of overrides,
//	because the map will replace the last one. This probably does leak vertex shaders on the GPU though.

// Todo: this is not a particularly good spot for the routine.  Need to move these compile/dissassemble routines
//	including those in Direct3D11Device.h into a separate file and include a .h file.
//	This routine plagarized from ReplaceShaders.

// Reload all of the patched shaders from the ShaderFixes folder, and add them to the override map,
// so that the new version will be used at VSSetShader and PSSetShader. File names are uniform in the form:
// 3c69e169edc8cd5f-ps_replace.txt

bool ReloadShader(const UINT64 hash, wchar_t *shaderPath, wchar_t *fileName, xxmi::d3d11::D3D11Device *device, string *errText, bool *createFailed)
{
	ShaderOverrideMap::iterator override;
	ID3D11DeviceChild* oldShader = nullptr;
	ID3DBlob* shaderCode;
	string shaderModel;
	wstring shaderType;		// "vs", "ps", "cs" maybe "gs"
	wstring headerLine;		// First line of the HLSL file.
	ShaderSource source;
	bool rc = true;

	// This is probably unnecessary, because we modify already existing map entries, but for consistency,
	// we'll wrap this.
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// Find the original shader bytecode in the mReloadedShaders Map.
	// This map contains entries for all shaders from the ShaderFixes and ShaderCache folder,
	// and can also include .bin files that were loaded directly.
	// We include ShaderCache because that allows moving files into ShaderFixes as they are identified.
	// This needs to use the value to find the key, so a linear search.
	// It's notable that the map can contain multiple copies of the same hash, used for different visual items, but with same original code.  We need to update all copies.
	const vector<ID3D11DeviceChild *> shaders = ShadersWithHash(hash);

	// The first error ends the loop below, and RevertMissingShaders reverts every shader that is not marked as found.
	for (ID3D11DeviceChild *const shader : shaders)
		G->shaders_d3d11.mReloadedShaders[shader].found = true;

	for (ID3D11DeviceChild *const shader : shaders)
	{
		const ShaderReloadMap::iterator iter = lookup_reloaded_shader(shader);
		if (iter != G->shaders_d3d11.mReloadedShaders.end())
		{
			oldShader = iter->first;
			shaderModel = iter->second.shaderModel;
			shaderType = iter->second.shaderType;
			source = iter->second.source;
			shaderCode = iter->second.byteCode;

			// If we didn't find an original shader, that is OK, because it might not have been loaded yet.
			// Just skip it in that case, because the new version will be loaded when it is used.
			if (oldShader == nullptr)
			{
				LogInfo("> failed to find original shader in mReloadedShaders: %ls\n", fileName);
				continue;
			}

			// Check if the user has overridden the shader model:
			const ShaderOverrideMap::iterator override = lookup_shaderoverride(hash);
			if (override != G->shaders_d3d11.mShaderOverrideMap.end()) {
				if (override->second.model[0])
					shaderModel = override->second.model;
			}

			// If shaderModel is "bin", that means the original was loaded as a binary object, and thus shaderModel is unknown.
			// Disassemble the binary to get that string.
			if (shaderModel.compare("bin") == 0)
			{
				shaderModel = GetShaderModel(shaderCode->GetBufferPointer(), shaderCode->GetBufferSize());
				if (shaderModel.empty())
					goto err;
				G->shaders_d3d11.mReloadedShaders[oldShader].shaderModel = shaderModel;
			}

			// Compile anew. If timestamp is unchanged, the code is unchanged, continue to next shader.
			ID3DBlob *pShaderBytecode = nullptr;
			if (!RegenerateShader(shaderPath, fileName, shaderModel.c_str(), hash, shaderType, shaderCode, &source, headerLine, &pShaderBytecode, errText))
				continue;

			// If we compiled but got nothing, that's a fatal error we need to report.
			if (pShaderBytecode == nullptr)
				goto err;

			if (!InstallReplacement(device, oldShader, pShaderBytecode->GetBufferPointer(), pShaderBytecode->GetBufferSize(), source, headerLine)) {
				if (createFailed)
					*createFailed = true;
				goto err;
			}

			LogInfo("> successfully reloaded shader: %ls\n", fileName);
		}
	}	// for every registered shader in mReloadedShaders 

out:
	LeaveCriticalSection(&G->locks.mCriticalSection);

	return rc;
err:
	rc = false;
	goto out;
}

// If a shader no longer exists in ShaderFixes,
// point it back to the original shader so that the replaced shaders are consistent with those in ShaderFixes.
// Especially useful if the decompiler creates a rendering issue in a shader we actually don't need,
// so we don't need to restart the game.
static void RevertMissingShaders()
{
	ID3D11DeviceChild* replacement = nullptr;
	ShaderReloadMap::iterator i;

	CriticalSectionGuard(&G->locks.mCriticalSection);

	for (i = G->shaders_d3d11.mReloadedShaders.begin(); i != G->shaders_d3d11.mReloadedShaders.end(); i++) {
		if (i->second.found)
			continue;

		const ShaderReplacementMap::iterator j = G->shaders_d3d11.mOriginalShaders.find(i->first);
		if (j == G->shaders_d3d11.mOriginalShaders.end())
			continue;
		replacement = j->second;

		if ((i->second.replacement == nullptr && i->first == replacement)
			|| replacement == i->second.replacement) {
			continue;
		}

		LogInfo("Reverting %016llx not found in ShaderFixes\n", i->second.hash);

		if (i->second.replacement)
			i->second.replacement->Release();

		replacement->AddRef();
		i->second.replacement = replacement;
		i->second.source = {};
		i->second.infoText.clear();

		// Any shaders that we revert become candidates for auto patching.
		// Elsewhere, when reloading the config we also clear the processed flag,
		// so that any updated patterns in the ini will be [re]applied:
		i->second.deferred_replacement_candidate = true;
	}
}

static bool IsLive(const ShaderSource &source, const OriginalShaderInfo &info)
{
	return info.source.hlsl == source.hlsl
		&& !CompareFileTime(&info.source.timeStamp, &source.timeStamp)
		&& info.source.includes == source.includes;
}

// Returns whether there is a valid cache; success tells whether it could be used.
static bool ReloadCachedShader(const UINT64 hash, const wstring &shaderType, const bool hlsl, xxmi::d3d11::D3D11Device *device, bool *success)
{
	char *code = nullptr;
	SIZE_T codeSize = 0;
	string shaderModel;
	ShaderSource source;

	if (!LoadBinaryShader(hash, shaderType.c_str(), hlsl, code, codeSize, shaderModel, source))
		return false;

	const std::unique_ptr<char[]> codeOwner(code);

	for (ID3D11DeviceChild *const oldShader : ShadersWithHash(hash)) {
		const ShaderReloadMap::iterator entry = lookup_reloaded_shader(oldShader);
		if (entry == G->shaders_d3d11.mReloadedShaders.end())
			continue;

		entry->second.found = true;
		if (!IsLive(source, entry->second))
			*success = InstallReplacement(device, oldShader, code, codeSize, source, L"") && *success;
	}

	return true;
}

// Returns whether the file exists and compiles; success tells whether that worked for a file that exists.
static bool ReloadShaderText(const UINT64 hash, const wstring &shaderType, const bool hlsl, xxmi::d3d11::D3D11Device *device, bool *success)
{
	wchar_t fileName[MAX_PATH];

	swprintf_s(fileName, MAX_PATH, L"%016llx-%ls%ls.txt", hash, shaderType.c_str(), hlsl ? L"_replace" : L"");
	const wstring path = wstring(G->shaders.SHADER_PATH) + L"\\" + fileName;
	if (GetFileAttributes(path.c_str()) == INVALID_FILE_ATTRIBUTES)
		return false;

	bool createFailed = false;
	const bool reloaded = ReloadShader(hash, G->shaders.SHADER_PATH, fileName, device, nullptr, &createFailed);
	*success = reloaded && *success;
	return reloaded || createFailed;
}

// Picks the same file as creating the shader does.
static bool ReloadShaderFix(const UINT64 hash, xxmi::d3d11::D3D11Device *device)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	const ShaderReloadMap &shaders = G->shaders_d3d11.mReloadedShaders;
	const auto registered = std::ranges::find_if(shaders, [hash](const auto &shader) { return shader.second.hash == hash; });
	if (registered == shaders.end())
		return true;

	const wstring shaderType = registered->second.shaderType;
	bool success = true;

	xxmi::core::LoadFirstShaderFix(
		[&](const bool hlsl) { return ReloadCachedShader(hash, shaderType, hlsl, device, &success); },
		[&](const bool hlsl) { return ReloadShaderText(hash, shaderType, hlsl, device, &success); });

	return success;
}

// The first 16 characters of the name of a ShaderFixes file.
static std::optional<UINT64> ShaderFileHash(const wchar_t *fileName)
{
	const wstring hash_text = wstring(fileName).substr(0, 16);
	wchar_t *hash_end;
	const UINT64 hash = wcstoull(hash_text.c_str(), &hash_end, 16);

	if (*hash_end)
		return std::nullopt;
	return hash;
}

// Collects the shaders that have a file in ShaderFixes.
// Returns false if the name of a .txt file has no hash.
static bool ListShaderFixes(std::set<UINT64> *hashes)
{
	WIN32_FIND_DATA findFileData;
	wchar_t pattern[MAX_PATH];
	bool success = true;

	swprintf_s(pattern, MAX_PATH, L"%ls\\????????????????-??*", G->shaders.SHADER_PATH);
	HANDLE hFind = FindFirstFile(pattern, &findFileData);
	if (hFind == INVALID_HANDLE_VALUE)
		return true;

	do {
		if (const std::optional<UINT64> hash = ShaderFileHash(findFileData.cFileName)) {
			hashes->insert(*hash);
		} else if (!_wcsicmp(wstring(xxmi::file_extension(findFileData.cFileName)).c_str(), L".txt")) {
			LogOverlayW(LOG_DIRE, L"Shader file name does not start with a hash: %ls\n", findFileData.cFileName);
			success = false;
		}
	} while (FindNextFile(hFind, &findFileData));
	FindClose(hFind);

	return success;
}

static void ClearFoundFlags()
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	for (ShaderReloadMap::iterator iter = G->shaders_d3d11.mReloadedShaders.begin(); iter != G->shaders_d3d11.mReloadedShaders.end(); iter++)
		iter->second.found = false;
}

void ReloadFixes(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

	if (!device)
		return;

	LogInfo("> reloading *_replace.txt fixes from ShaderFixes\n");

	if (G->shaders.SHADER_PATH[0])
	{
		// Clears any notices currently displayed on the overlay.
		// This ensures that any notices that haven't timed out yet
		// (e.g. from a previous failed reload attempt) are removed,
		// so that the only messages displayed will be relevant to the current reload attempt.
		//
		// The config reload is separate and will also attempt to clear old notices - ClearNotices() itself will ensure that only the first one of these actually takes effect in the current frame.
		ClearNotices();

		ClearFoundFlags();

		RebuildShaderFixesIndex();

		std::set<UINT64> hashes;
		bool success = ListShaderFixes(&hashes);

		for (const UINT64 hash : hashes)
			success = ReloadShaderFix(hash, device) && success;

		// Any shaders in the map not visited, we want to revert back to original.
		// We do this even if a shader failed,
		// because we should still revert other shaders.
		RevertMissingShaders();

		if (success)
		{
			LogOverlay(LOG_INFO, "> successfully reloaded shaders from ShaderFixes\n");
		}
		else
		{
			LogOverlay(LOG_DIRE, "> FAILED to reload shaders from ShaderFixes\n");
			BeepFailure();
		}
	}
}

// bo3b: For this routine, we have a lot of warnings in x64, from converting a size_t result into the needed DWORD type for the Write calls.  These are writing 256 byte strings, so there is never a chance that it 
//  will lose data, so rather than do anything heroic here, I'm just doing type casts on the strlen function.

DWORD castStrLen(const char* string)
{
	return static_cast<DWORD>(strlen(string));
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
void DumpUsage(const wchar_t *dir)
{
	wstring path = dir ? wstring(dir) + L"\\" : install_directory();
	path += L"ShaderUsage.txt";
	if (!check_path_length(path, L"ShaderUsage.txt"))
		return;

	HANDLE f = CreateFile(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, 0, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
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
