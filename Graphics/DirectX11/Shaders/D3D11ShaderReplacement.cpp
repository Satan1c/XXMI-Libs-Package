#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/D3D11Device.h"

#include <D3Dcompiler.h>
#include <algorithm>
#include <optional>
#include <span>

#include "Core/Logging/log.h"
#include "Core/ShaderText.h"
#include "Graphics/DirectX11/util.h"
#include "Core/Text.h"
#include "Core/shader.h"
#include "HLSLDecompiler/DecompileHLSL.h"
#include "D3D_Shaders/stdafx.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include "Graphics/DirectX11/Shaders/ShaderIncludeFiles.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"

// For any given vertex or pixel shader from the ShaderFixes folder,
// we need to track them at load time so that we can associate a given active shader with an override file.
// This allows us to reload the shaders dynamically, and do on-the-fly fix testing.
// ShaderModel is usually something like "vs_5_0", but "bin" is a valid ShaderModel string,
// and tells the reloader to disassemble the .bin file to determine the shader model.

// Currently, critical lock must be taken BEFORE this is called.

static void RegisterForReload(const xxmi::d3d11::D3D11Device *device, ID3D11DeviceChild* ppShader, UINT64 hash, wstring shaderType, string shaderModel,
	ID3D11ClassLinkage* pClassLinkage, ID3DBlob* byteCode, const ShaderSource &source, wstring text, bool deferred_replacement_candidate)
{
	LogInfo("    shader registered for possible reloading: %016llx_%ls as %s - %ls\n", hash, shaderType.c_str(), shaderModel.c_str(), text.c_str());

	// Pretty sure we had a bug before,
	// since we would save a pointer to the class linkage object without bumping its refcount,
	// but I don't know of any game that uses this to test it.
	if (pClassLinkage)
		pClassLinkage->AddRef();

	G->shaders_d3d11.mReloadedShaders[ppShader].device = device;
	G->shaders_d3d11.mReloadedShaders[ppShader].hash = hash;
	G->shaders_d3d11.mReloadedShaders[ppShader].shaderType = shaderType;
	G->shaders_d3d11.mReloadedShaders[ppShader].shaderModel = shaderModel;
	G->shaders_d3d11.mReloadedShaders[ppShader].linkage = pClassLinkage;
	G->shaders_d3d11.mReloadedShaders[ppShader].byteCode = byteCode;
	G->shaders_d3d11.mReloadedShaders[ppShader].source = source;
	G->shaders_d3d11.mReloadedShaders[ppShader].replacement = nullptr;
	G->shaders_d3d11.mReloadedShaders[ppShader].infoText = text;
	G->shaders_d3d11.mReloadedShaders[ppShader].deferred_replacement_candidate = deferred_replacement_candidate;
	G->shaders_d3d11.mReloadedShaders[ppShader].deferred_replacement_processed = false;
	G->shaders_d3d11.mReloadedShaders[ppShader].regex_job.reset();
}


// Helper routines for ReplaceShader, as a way to factor out some of the inline code,
// in order to make it more clear, and as a first step toward full refactoring.

// This routine exports the original binary shader from the game, the cso.  It is a hidden
// feature in the d3dx.ini.  Seems like it might be nice to have them named *_orig.bin, to
// make them more clear.

static void ExportOrigBinary(UINT64 hash, const wchar_t *pShaderType, const void *pShaderBytecode, SIZE_T pBytecodeLength)
{
	wchar_t path[MAX_PATH];
	HANDLE f;
	bool exists = false;

	swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls.bin", G->shaders.SHADER_CACHE_PATH, hash, pShaderType);
	f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);

	if (f != INVALID_HANDLE_VALUE)
	{
		int cnt = 0;

		while (f != INVALID_HANDLE_VALUE)
		{
			// Check if same file.
			const DWORD dataSize = GetFileSize(f, 0);
			char *buf = new char[dataSize];
			DWORD readSize;

			if (!ReadFile(f, buf, dataSize, &readSize, 0) || dataSize != readSize)
				LogInfo("  Error reading file.\n");
			CloseHandle(f);

			if (dataSize == pBytecodeLength && !memcmp(pShaderBytecode, buf, dataSize))
				exists = true;
			delete[] buf;

			if (exists)
				break;
			swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls_%d.bin", G->shaders.SHADER_CACHE_PATH, hash, pShaderType, ++cnt);
			f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
		}
	}

	if (!exists)
	{
		FILE *fw;

		wfopen_ensuring_access(&fw, path, L"wb");

		if (fw)
		{
			LogInfoW(L"    storing original binary shader to %s\n", path);
			fwrite(pShaderBytecode, 1, pBytecodeLength, fw);
			fclose(fw);
		}
		else
		{
			LogInfoW(L"    error storing original binary shader to %s\n", path);
		}
	}
}


static bool GetFileLastWriteTime(const wchar_t *path, FILETIME *ftWrite)
{
	HANDLE f;

	f = CreateFile(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return false;

	GetFileTime(f, nullptr, nullptr, ftWrite);
	CloseHandle(f);
	return true;
}

static bool CheckCacheIsCurrent(HANDLE binHandle, const wchar_t *binPath, ShaderSource &pSource)
{
	FILETIME txtTime, binTime;

	const std::optional<std::wstring> txtPath = xxmi::replace_extension(binPath, L".bin", L".txt");
	if (!txtPath) {
		LogInfo("    WARNING: Unable to validate timestamp of %S - not a .bin file\n", binPath);
		return true;
	}

	if (GetFileLastWriteTime(txtPath->c_str(), &txtTime) && GetFileTime(binHandle, nullptr, nullptr, &binTime)) {
		// We need to compare the timestamp on the .bin and .txt files.
		// This needs to be an exact match to ensure that the .bin file corresponds to this .txt file
		// (and we need to explicitly set this timestamp when creating the .bin file).
		// Just checking for newer modification time is not enough,
		// since the .txt files in the zip files that fixes are distributed in contain a timestamp that may be older than .bin files generated on an end-users system.
		if (CompareFileTime(&binTime, &txtTime))
			return false;

		// It no longer matters which timestamp we save for later comparison, since they need to match,
		// but we save the .txt file's timestamp since that is the one we are comparing against later.
		pSource.timeStamp = txtTime;

		return !pSource.hlsl || CachedShaderIncludesUnchanged(binPath, &pSource.includes);
	}

	// If we couldn't get the timestamps it probably means the corresponding .txt file no longer exists.
	// This is actually a bit of an odd (but not impossible) situation to be in - if a user used uninstall.bat when updating a fix they should have removed any stale .bin files as well,
	// and if they didn't use uninstall.bat then they should only be adding new files...
	// so how did a shader that used to be present disappear but leave the cache next to it?
	//
	// A shaderhacker might hit this if they removed the .txt file but not the .bin file,
	// but we could consider that to be user error, so it's not clear any policy here would be correct.
	// Alternatively, a fix might have been shipped with only .bin files - historically we have allowed
	// (but discouraged) that scenario, so for now we issue a warning but allow it.
	LogInfo("    WARNING: Unable to validate timestamp of %S"
			" - no corresponding .txt file?\n", binPath);
	return true;
}

static bool LoadCachedShader(wchar_t *binPath, const wchar_t *pShaderType,
	__out char* &pCode, SIZE_T &pCodeSize, string &pShaderModel, ShaderSource &pSource)
{
	HANDLE f;
	DWORD codeSize, readSize;

	f = CreateFile(binPath, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
		return false;

	if (!CheckCacheIsCurrent(f, binPath, pSource)) {
		LogInfoW(L"    Discarding stale cached shader: %s\n", binPath);
		goto bail_close_handle;
	}

	LogInfoW(L"    Replacement binary shader found: %s\n", binPath);
	WarnIfConflictingShaderExists(binPath, end_user_conflicting_shader_msg);

	codeSize = GetFileSize(f, 0);
	pCode = new char[codeSize];
	if (!ReadFile(f, pCode, codeSize, &readSize, 0)
		|| codeSize != readSize)
	{
		LogInfo("    Error reading binary file.\n");
		goto err_free_code;
	}

	pCodeSize = codeSize;
	LogInfo("    Bytecode loaded. Size = %Iu\n", pCodeSize);
	CloseHandle(f);

	pShaderModel = "bin";		// tag it as reload candidate, but needing disassemble

	return true;

err_free_code:
	delete[] pCode;
	pCode = nullptr;
bail_close_handle:
	CloseHandle(f);
	return false;
}

// Load .bin shaders from the ShaderFixes folder as cached shaders.
// This will load either the *_replace.bin (hlsl), or the *.bin variant.

static bool LoadBinaryShader(__in UINT64 hash, const wchar_t *pShaderType, const bool hlsl,
	__out char* &pCode, SIZE_T &pCodeSize, string &pShaderModel, ShaderSource &pSource)
{
	wchar_t path[MAX_PATH];

	swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls%ls.bin", G->shaders.SHADER_PATH, hash, pShaderType, hlsl ? L"_replace" : L"");
	if (!ShaderFixesMayContain(path))
		return false;

	pSource = {};
	pSource.hlsl = hlsl;
	return LoadCachedShader(path, pShaderType, pCode, pCodeSize, pShaderModel, pSource);
}


// Load an HLSL text file as the replacement shader.  Recompile it using D3DCompile.
// If caching is enabled, save a .bin replacement for this new shader.

static bool ReplaceHLSLShader(__in UINT64 hash, const wchar_t *pShaderType,
	__in const void *pShaderBytecode, SIZE_T pBytecodeLength, const char *pOverrideShaderModel,
	__out char* &pCode, SIZE_T &pCodeSize, string &pShaderModel, ShaderSource &pSource, wstring &pHeaderLine)
{
	wchar_t path[MAX_PATH];
	HANDLE f;
	string shaderModel;

	swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls_replace.txt", G->shaders.SHADER_PATH, hash, pShaderType);
	f = ShaderFixesMayContain(path)
		? CreateFile(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)
		: INVALID_HANDLE_VALUE;
	if (f != INVALID_HANDLE_VALUE)
	{
		LogInfo("    Replacement shader found. Loading replacement HLSL code.\n");
		WarnIfConflictingShaderExists(path, end_user_conflicting_shader_msg);

		const DWORD srcDataSize = GetFileSize(f, 0);
		char *srcData = new char[srcDataSize];
		DWORD readSize;
		FILETIME ftWrite;
		if (!ReadFile(f, srcData, srcDataSize, &readSize, 0)
			|| !GetFileTime(f, nullptr, nullptr, &ftWrite)
			|| srcDataSize != readSize)
			LogInfo("    Error reading file.\n");
		CloseHandle(f);
		LogInfo("    Source code loaded. Size = %d\n", srcDataSize);

		// Disassemble old shader to get shader model.
		shaderModel = GetShaderModel(pShaderBytecode, pBytecodeLength);
		if (shaderModel.empty())
		{
			LogInfo("    disassembly of original shader failed.\n");

			delete[] srcData;
		}
		else
		{
			// Any HLSL compiled shaders are reloading candidates, if moved to ShaderFixes
			pShaderModel = shaderModel;
			pSource = {};
			pSource.timeStamp = ftWrite;
			pSource.hlsl = true;
			pHeaderLine = utf8_first_line_to_wstring(std::span<const char>(srcData, srcDataSize));

			// Way too many obscure interractions in this function,
			// using another temporary variable to not modify anything already here and reduce the risk of breaking it in some subtle way:
			const char *tmpShaderModel;

			if (pOverrideShaderModel)
				tmpShaderModel = pOverrideShaderModel;
			else
				tmpShaderModel = shaderModel.c_str();

			// Compile replacement.
			LogInfo("    compiling replacement HLSL code with shader model %s\n", tmpShaderModel);

			// TODO: Add #defines for StereoParams and IniParams

			ID3DBlob *errorMsgs = nullptr;
			ID3DBlob *compiledOutput = 0;
			// Pass the real filename and use the standard include handler,
			// so that #include will work with a relative path from the shader itself.
			const string apath = ShaderSourceName(path);
			MigotoIncludeHandler include_handler(apath.c_str());
			const HRESULT ret = D3DCompile(srcData, srcDataSize, apath.c_str(), 0,
				G->shaders.recursive_include == -1 ? D3D_COMPILE_STANDARD_FILE_INCLUDE : &include_handler,
				"main", tmpShaderModel, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &compiledOutput, &errorMsgs);
			pSource.includes = include_handler.files();
			delete[] srcData; srcData = 0;
			if (compiledOutput)
			{
				pCodeSize = compiledOutput->GetBufferSize();
				pCode = new char[pCodeSize];
				memcpy(pCode, compiledOutput->GetBufferPointer(), pCodeSize);
				compiledOutput->Release(); compiledOutput = 0;
			}

			LogInfo("    compile result of replacement HLSL shader: %x\n", ret);

			if (LogFile && errorMsgs)
			{
				LPVOID errMsg = errorMsgs->GetBufferPointer();
				const SIZE_T errSize = errorMsgs->GetBufferSize();
				LogInfo("--------------------------------------------- BEGIN ---------------------------------------------\n");
				fwrite(errMsg, 1, errSize - 1, LogFile);
				LogInfo("---------------------------------------------- END ----------------------------------------------\n");
			}
			if (errorMsgs)
				errorMsgs->Release();

			// Cache binary replacement.
			if (G->shaders.CACHE_SHADERS && pCode)
			{
				swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls_replace.bin", G->shaders.SHADER_PATH, hash, pShaderType);
				FILE *fw;
				wfopen_ensuring_access(&fw, path, L"wb");
				if (fw)
				{
					LogInfo("    storing compiled shader to %S\n", path);
					ShaderFixesIndexAdd(path);
					fwrite(pCode, 1, pCodeSize, fw);
					fclose(fw);

					// Set the last modified timestamp on the cached shader to match the .txt file it is created from,
					// so we can later check its validity:
					ValidateCachedShader(path, &ftWrite, pSource.includes);
				} else
					LogInfo("    error writing compiled shader to %S\n", path);
			}
		}
	}
	return !!pCode;
}


// If a matching file exists, load an ASM text shader as a replacement for a shader.
// Reassemble it, and return the binary.
//
// Changing the output of this routine to be simply .bin files.
// We had some old test code for assembler validation,
// but that just causes confusion.  Retiring the *_reasm.txt
// files as redundant.
// Files are like:
//  cc79d4a79b16b59c-vs.txt  as ASM text
//  cc79d4a79b16b59c-vs.bin  as reassembled binary shader code
//
// Using this naming convention,
// because we already have multiple fixes that use the *-vs.txt format to mean ASM text files,
// and changing all of those seems unnecessary.  This will parallel the use
// of HLSL files like:
//  cc79d4a79b16b59c-vs_replace.txt   as HLSL text
//  cc79d4a79b16b59c-vs_replace.bin   as recompiled binary shader code
//
// So it should be clear by name, what type of file they are.

static bool ReplaceASMShader(__in UINT64 hash, const wchar_t *pShaderType, const void *pShaderBytecode, SIZE_T pBytecodeLength,
	__out char* &pCode, SIZE_T &pCodeSize, string &pShaderModel, ShaderSource &pSource, wstring &pHeaderLine)
{
	wchar_t path[MAX_PATH];
	HANDLE f;
	string shaderModel;

	swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls.txt", G->shaders.SHADER_PATH, hash, pShaderType);
	f = ShaderFixesMayContain(path)
		? CreateFile(path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)
		: INVALID_HANDLE_VALUE;
	if (f != INVALID_HANDLE_VALUE)
	{
		LogInfo("    Replacement ASM shader found. Assembling replacement ASM code.\n");
		WarnIfConflictingShaderExists(path, end_user_conflicting_shader_msg);

		const DWORD srcDataSize = GetFileSize(f, 0);
		vector<char> asmTextBytes(srcDataSize);
		DWORD readSize;
		FILETIME ftWrite;
		if (!ReadFile(f, asmTextBytes.data(), srcDataSize, &readSize, 0)
			|| !GetFileTime(f, nullptr, nullptr, &ftWrite)
			|| srcDataSize != readSize)
			LogInfo("    Error reading file.\n");
		CloseHandle(f);
		LogInfo("    Asm source code loaded. Size = %d\n", srcDataSize);

		// Disassemble old shader to get shader model.
		shaderModel = GetShaderModel(pShaderBytecode, pBytecodeLength);
		if (shaderModel.empty())
		{
			LogInfo("    disassembly of original shader failed.\n");
		}
		else
		{
			// Any ASM shaders are reloading candidates, if moved to ShaderFixes
			pShaderModel = shaderModel;
			pSource = {};
			pSource.timeStamp = ftWrite;
			pHeaderLine = utf8_first_line_to_wstring(std::span<const char>(asmTextBytes.data(), asmTextBytes.size()));

			vector<byte_t> byteCode(pBytecodeLength);
			memcpy(byteCode.data(), pShaderBytecode, pBytecodeLength);

			// Re-assemble the ASM text back to binary
			try
			{
				vector<AssemblerParseError> parse_errors;
				byteCode = AssembleFluganWithOptionalSignatureParsing(&asmTextBytes, G->shaders.assemble_signature_comments, &byteCode, &parse_errors);

				// Assuming the re-assembly worked, let's make it the active shader code.
				pCodeSize = byteCode.size();
				pCode = new char[pCodeSize];
				memcpy(pCode, byteCode.data(), pCodeSize);

				// Cache binary replacement.
				if (parse_errors.empty()) {
					if (G->shaders.CACHE_SHADERS && pCode && parse_errors.empty())
					{
						// Write reassembled binary output as a cached shader.
						FILE *fw;
						swprintf_s(path, MAX_PATH, L"%ls\\%016llx-%ls.bin", G->shaders.SHADER_PATH, hash, pShaderType);
						wfopen_ensuring_access(&fw, path, L"wb");
						if (fw)
						{
							LogInfoW(L"    storing reassembled binary to %s\n", path);
							ShaderFixesIndexAdd(path);
							fwrite(byteCode.data(), 1, byteCode.size(), fw);
							fclose(fw);

							// Set the last modified timestamp on the cached shader to match the .txt file it is created from,
							// so we can later check its validity:
							set_file_last_write_time(path, &ftWrite);
						}
						else
						{
							LogInfoW(L"    error storing reassembled binary to %s\n", path);
						}
					}
				} else {
					// Parse errors are currently being treated as non-fatal on creation time replacement and ShaderRegex for backwards compatibility
					// (live shader reload is fatal).
					for (const auto &parse_error : parse_errors)
						LogOverlay(LOG_NOTICE, "%S: %s\n", path, parse_error.what());

					// Do not record the timestamp so that F10 will reload the shader even if not touched in the meantime allowing the shaderhackers to see their bugs.
					// For much the same reason we disable caching these shaders above
					// (though that is not retrospective if a cache already existed).
					pSource.timeStamp = {0};
				}
			}
			catch (const exception &e)
			{
				LogOverlay(LOG_WARNING, "Error assembling %S: %s\n",
						path, e.what());
			}
		}
	}

	return !!pCode;
}

static bool DecompileAndPossiblyPatchShader(__in UINT64 hash,
		const wchar_t *pShaderType, const void *pShaderBytecode,
		SIZE_T BytecodeLength, __out char* &pCode, SIZE_T &pCodeSize,
		string &pShaderModel,
		const wstring &pHeaderLine, const wchar_t *shaderType,
		string &foundShaderModel, ShaderSource &source,
		const char *overrideShaderModel)
{
	wchar_t val[MAX_PATH];
	string asmText;
	FILE *fw = nullptr;
	string shaderModel = "";
	bool patched = false;
	bool errorOccurred = false;
	HRESULT hr;

	if (!G->shaders.EXPORT_HLSL && !G->runtime_d3d11.decompiler_settings.recompileVs)
		return false;

	// Skip?
	swprintf_s(val, MAX_PATH, L"%ls\\%016llx-%ls_bad.txt", G->shaders.SHADER_PATH, hash, shaderType);
	if (ShaderFixesMayContain(val) && GetFileAttributes(val) != INVALID_FILE_ATTRIBUTES) {
		LogInfo("    skipping shader marked bad. %S\n", val);
		return false;
	}

	// Store HLSL export files in ShaderCache, auto-Fixed shaders in ShaderFixes
	if (G->shaders.EXPORT_HLSL >= 1)
		swprintf_s(val, MAX_PATH, L"%ls\\%016llx-%ls_replace.txt", G->shaders.SHADER_CACHE_PATH, hash, shaderType);
	else
		swprintf_s(val, MAX_PATH, L"%ls\\%016llx-%ls_replace.txt", G->shaders.SHADER_PATH, hash, shaderType);

	// If we can open the file already, it exists, and thus we should skip doing this slow operation again.
	// With EXPORT_HLSL the file is in ShaderCache, which the ShaderFixes index does not cover.
	if ((G->shaders.EXPORT_HLSL >= 1 || ShaderFixesMayContain(val)) && GetFileAttributes(val) != INVALID_FILE_ATTRIBUTES)
		return false;

	// Disassemble old shader for fixing.
	asmText = BinaryToAsmText(pShaderBytecode, BytecodeLength, false);
	if (asmText.empty()) {
		LogInfo("    disassembly of original shader failed.\n");
		return false;
	}

	// Decompile code.
	LogInfo("    creating HLSL representation.\n");

	ParseParameters p;
	p.bytecode = pShaderBytecode;
	p.bytecodeSize = BytecodeLength;
	p.asmText = asmText.c_str();
	p.asmTextSize = asmText.size();
	p.ZeroOutput = false;
	p.G = &G->runtime_d3d11.decompiler_settings;
	const string decompiledCode = DecompileBinaryHLSL(p, patched, shaderModel, errorOccurred);
	if (!decompiledCode.size() || errorOccurred)
	{
		LogInfo("    error while decompiling.\n");
		return false;
	}

	if ((G->shaders.EXPORT_HLSL >= 1) || (G->shaders.EXPORT_FIXED && patched))
	{
		const errno_t err = wfopen_ensuring_access(&fw, val, L"wb");
		if (err != 0 || !fw)
		{
			LogInfo("    !!! Fail to open replace.txt file: 0x%x\n", err);
			return false;
		}

		LogInfo("    storing patched shader to %S\n", val);
		if (G->shaders.EXPORT_HLSL < 1)
			ShaderFixesIndexAdd(val);

		// Save decompiled HLSL code to that new file.
		fwrite(decompiledCode.c_str(), 1, decompiledCode.size(), fw);

		// Now also write the ASM text to the shader file as a set of comments at the bottom.
		// That will make the ASM code the master reference for fixing shaders,
		// and should be more convenient, especially in light of the numerous decompiler bugs we see.
		if (G->shaders.EXPORT_HLSL >= 2)
		{
			fprintf_s(fw, "\n\n/*~~~~~~~~~~~~~~~~~~~~~~~~~~~~~ Original ASM ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\n");
			fwrite(asmText.c_str(), 1, asmText.size(), fw);
			fprintf_s(fw, "\n//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~*/\n");

		}
	}

	// Let's re-compile every time we create a new one, regardless.  Previously this would only re-compile
	// after auto-fixing shaders. This makes shader Decompiler errors more obvious.

	// Way too many obscure interractions in this function,
	// using another temporary variable to not modify anything already here and reduce the risk of breaking it in some subtle way:
	const char *tmpShaderModel;

	if (overrideShaderModel)
		tmpShaderModel = overrideShaderModel;
	else
		tmpShaderModel = shaderModel.c_str();

	LogInfo("    compiling fixed HLSL code with shader model %s, size = %Iu\n", tmpShaderModel, decompiledCode.size());

	// TODO: Add #defines for StereoParams and IniParams

	ID3DBlob *pErrorMsgs = nullptr;
	ID3DBlob *pCompiledOutput = nullptr;
	// Probably unecessary here since this shader is one we freshly decompiled,
	// but for consistency pass the path here as well,
	// so that the standard include handler can correctly handle includes with paths relative to the shader itself:
	const string apath = xxmi::locale_narrow(val);
	hr = D3DCompile(decompiledCode.c_str(), decompiledCode.size(), apath.c_str(), 0, D3D_COMPILE_STANDARD_FILE_INCLUDE,
		"main", tmpShaderModel, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pCompiledOutput, &pErrorMsgs);
	LogInfo("    compile result of fixed HLSL shader: %x\n", hr);

	if (LogFile && pErrorMsgs)
	{
		LPVOID errMsg = pErrorMsgs->GetBufferPointer();
		const SIZE_T errSize = pErrorMsgs->GetBufferSize();
		LogInfo("--------------------------------------------- BEGIN ---------------------------------------------\n");
		fwrite(errMsg, 1, errSize - 1, LogFile);
		LogInfo("------------------------------------------- HLSL code -------------------------------------------\n");
		fwrite(decompiledCode.c_str(), 1, decompiledCode.size(), LogFile);
		LogInfo("\n---------------------------------------------- END ----------------------------------------------\n");

		// And write the errors to the HLSL file as comments too, as a more convenient spot to see them.
		if (fw)
		{
			fprintf_s(fw, "\n\n/*~~~~~~~~~~~~~~~~~~~~~~~~~~~~ HLSL errors ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\n");
			fwrite(errMsg, 1, errSize - 1, fw);
			fprintf_s(fw, "~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~*/\n");
		}
	}
	if (pErrorMsgs)
		pErrorMsgs->Release();

	// If requested by .ini, also write the newly re-compiled assembly code to the file.  This gives a direct
	// comparison between original ASM, and recompiled ASM.
	if ((G->shaders.EXPORT_HLSL >= 3) && pCompiledOutput)
	{
		asmText = BinaryToAsmText(pCompiledOutput->GetBufferPointer(), pCompiledOutput->GetBufferSize(), G->shaders.patch_cb_offsets);
		if (asmText.empty())
		{
			LogInfo("    disassembly of recompiled shader failed.\n");
		}
		else
		{
			fprintf_s(fw, "\n\n/*~~~~~~~~~~~~~~~~~~~~~~~~~~~~ Recompiled ASM ~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~\n");
			fwrite(asmText.c_str(), 1, asmText.size(), fw);
			fprintf_s(fw, "\n//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~*/\n");
		}
	}

	if (pCompiledOutput)
	{
		// If the shader has been auto-fixed, return it as the live shader.
		// For just caching shaders, we return zero so it won't affect game visuals.
		if (patched)
		{
			pCodeSize = pCompiledOutput->GetBufferSize();
			pCode = new char[pCodeSize];
			memcpy(pCode, pCompiledOutput->GetBufferPointer(), pCodeSize);
		}
		pCompiledOutput->Release();
		pCompiledOutput = nullptr;
	}

	if (fw)
	{
		// The buffered text reaches the file on close, which moves its write time:
		fclose(fw);

		// Any HLSL compiled shaders are reloading candidates, if moved to ShaderFixes
		foundShaderModel = shaderModel;
		source = {};
		source.hlsl = true;
		if (!GetFileLastWriteTime(val, &source.timeStamp))
			LogInfo("    unable to read the write time of %S, it will be reloaded on the next reload_fixes\n", val);
	}

	return !!pCode;
}

// Fairly bold new strategy here for ReplaceShader.
// This is called at launch to replace any shaders that we might want patched to fix problems.
// It would previously use both ShaderCache, and ShaderFixes both to fix shaders,
// but this is problematic in that broken shaders dumped as part of universal cache could be buggy,
// and generated visual anomolies.  Moreover,
// we don't really want every file to patched, just the ones we need.

// I'm moving to a model where only stuff in ShaderFixes is active, and stuff in ShaderCache is for reference.
// This will allow us to dump and use the ShaderCache for offline fixes,
// looking for similar fix patterns, and also make them live by moving them to ShaderFixes.
// For auto-fixed shaders- rather than leave them in ShaderCache,
// when they are fixed, we'll move them into ShaderFixes as being live.

// Only used in CreateXXXShader (Vertex, Pixel, Compute, Geometry, Hull, Domain)

// This whole function is in need of major refactoring.
// At a quick glance I can see several code paths that will leak objects, and in general it is far,
// too long and complex - the human brain has between 5 an 9 (typically 7) general purpose registers,
// but this function requires far more than that to understand.
// I've added comments to a few objects that can leak,
// but there's little value in fixing one or two problems without tackling the whole thing,
// but I need to understand it better before I'm willing to start refactoring it. -DarkStarSword
//
// Chapter 6 of the Linux coding style guidelines is worth a read:
//   https://www.kernel.org/doc/Documentation/CodingStyle
//
// In general I (bo3b) agree, but would hesitate to apply a C style guide to kinda/sorta C++ code.
// A sort of mix of the linux guide and C++ is Google's Style Guide:
//   https://google.github.io/styleguide/cppguide.html
//
// Apparently serious C++ programmers hate it, so that must mean it makes things simpler and clearer.
// We could stand to even have just a style template in VS that would make everything consistent at a minimum.  I'd say refactoring this sucker is
// higher value though.
//
// I hate to make a bad thing worse, but I need to return yet another parameter here,
// the string read from the first line of the HLSL file.  This the logical place for
// it because the file is already open and read into memory.

char* xxmi::d3d11::D3D11Device::_ReplaceShaderFromShaderFixes(const UINT64 hash, const wchar_t *shaderType, const void *pShaderBytecode,
	SIZE_T BytecodeLength, SIZE_T &pCodeSize, string &foundShaderModel, ShaderSource &source,
	wstring &headerLine, const char *overrideShaderModel)
{
	foundShaderModel = "";
	source = {};

	char *pCode = 0;

	if (!G->shaders.SHADER_PATH[0] || !G->shaders.SHADER_CACHE_PATH[0])
		return nullptr;

	// Export every original game shader as a .bin file.
	if (G->shaders.EXPORT_BINARY)
		ExportOrigBinary(hash, shaderType, pShaderBytecode, BytecodeLength);

	// Export every shader seen as an ASM text file.
	if (G->shaders.EXPORT_SHADERS)
		CreateAsmTextFile(G->shaders.SHADER_CACHE_PATH, hash, shaderType, pShaderBytecode, BytecodeLength, G->shaders.patch_cb_offsets);


	// Read the binary compiled shaders, as previously cached shaders.  This is how
	// fixes normally ship, so that we just load previously compiled/assembled shaders.
	if (LoadBinaryShader(hash, shaderType, true, pCode, pCodeSize, foundShaderModel, source))
		return pCode;

	// Load previously created HLSL shaders, but only from ShaderFixes.
	if (ReplaceHLSLShader(hash, shaderType, pShaderBytecode, BytecodeLength, overrideShaderModel,
				pCode, pCodeSize, foundShaderModel, source, headerLine)) {
		return pCode;
	}

	// If still not found, look for replacement ASM shaders, cached first.
	// They come after the HLSL text too, so that a valid ASM cache cannot hide an HLSL file without one.
	if (LoadBinaryShader(hash, shaderType, false, pCode, pCodeSize, foundShaderModel, source))
		return pCode;

	if (ReplaceASMShader(hash, shaderType, pShaderBytecode, BytecodeLength,
				pCode, pCodeSize, foundShaderModel, source, headerLine)) {
		return pCode;
	}

	if (DecompileAndPossiblyPatchShader(hash, shaderType, pShaderBytecode, BytecodeLength,
				pCode, pCodeSize, foundShaderModel, headerLine,
				shaderType, foundShaderModel, source, overrideShaderModel)) {
		return pCode;
	}

	return nullptr;
}

// This function handles shaders replaced from ShaderFixes at load time with or without hunting.
//
// When hunting is disabled we don't save off the original shader unless we determine that we need it for depth or partner filtering.  These shaders are
// not candidates for the auto patch engine.
//
// When hunting is enabled we always save off the original shader,
// because the answer to "do we need the original?" is "...maybe?"
template <class ID3D11Shader,
	 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
			 __in const void *pShaderBytecode,
			 __in SIZE_T BytecodeLength,
			 __in_opt ID3D11ClassLinkage *pClassLinkage,
			 __out_opt ID3D11Shader **ppShader)
	 >
HRESULT xxmi::d3d11::D3D11Device::ReplaceShaderFromShaderFixes(const UINT64 hash,
		const void *pShaderBytecode, SIZE_T BytecodeLength,
		ID3D11ClassLinkage *pClassLinkage, ID3D11Shader **ppShader,
		const wchar_t *shaderType)
{
	ShaderOverrideMap::iterator override;
	const char *overrideShaderModel = nullptr;
	SIZE_T replaceShaderSize;
	string shaderModel;
	wstring headerLine;
	ShaderSource source;
	HRESULT hr = E_FAIL;

	// Check if the user has overridden the shader model:
	override = lookup_shaderoverride(hash);
	if (override != G->shaders_d3d11.mShaderOverrideMap.end()) {
		if (override->second.model[0])
			overrideShaderModel = override->second.model;
	}

	const char *replaceShader = _ReplaceShaderFromShaderFixes(hash, shaderType,
			pShaderBytecode, BytecodeLength, replaceShaderSize,
			shaderModel, source, headerLine, overrideShaderModel);
	if (!replaceShader)
		return E_FAIL;

	// Create the new shader.
	LogDebug("    D3D11Device::Create%lsShader.  Device: %p\n", shaderType, this);

	*ppShader = nullptr; // Appease the static analysis gods
	hr = (_orig->*OrigCreateShader)(replaceShader, replaceShaderSize, pClassLinkage, ppShader);
	if (FAILED(hr)) {
		LogInfo("    error replacing shader.\n");
		goto out_delete;
	}

	CleanupShaderMaps(*ppShader);

	LogInfo("    shader successfully replaced.\n");

	if (G->hunting.hunting) {
		// Hunting mode:  keep byteCode around for possible replacement or marking
		ID3DBlob* blob;
		hr = D3DCreateBlob(BytecodeLength, &blob);
		if (SUCCEEDED(hr)) {
			// We save the *original* shader bytecode, not the replaced shader,
			// because we will use this in CopyToFixes and ShaderRegex in the event that the shader is deleted.
			memcpy(blob->GetBufferPointer(), pShaderBytecode, blob->GetBufferSize());
			EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			RegisterForReload(this, *ppShader, hash, shaderType, shaderModel, pClassLinkage, blob, source, headerLine, false);
			LeaveCriticalSection(&G->locks.mCriticalSection);
		}
	}

	// FIXME: We have some very similar data structures that we should merge together:
	// mReloadedShaders and mOriginalShader.
	KeepOriginalShader<ID3D11Shader, OrigCreateShader>
		(hash, shaderType, *ppShader, pShaderBytecode, BytecodeLength, pClassLinkage);

out_delete:
	delete replaceShader;
	return hr;
}

// This function handles shaders that were *NOT* replaced from ShaderFixes
//
// When hunting is disabled we don't save off the original shader unless we determine that we need it for for deferred analysis in the auto patch engine.
// These are not candidates for depth or partner filtering,
// since that would require a ShaderOverride and a manually patched shader (ok,
// technically we could with an auto patched shader,
// but those are deprecated features - don't encourage them!)
//
// When hunting is enabled we always save off the original shader,
// because the answer to "do we need the original?" is "...maybe?"
template <class ID3D11Shader,
	 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
			 __in const void *pShaderBytecode,
			 __in SIZE_T BytecodeLength,
			 __in_opt ID3D11ClassLinkage *pClassLinkage,
			 __out_opt ID3D11Shader **ppShader)
	 >
HRESULT xxmi::d3d11::D3D11Device::ProcessShaderNotFoundInShaderFixes(const UINT64 hash,
		const void *pShaderBytecode, SIZE_T BytecodeLength,
		ID3D11ClassLinkage *pClassLinkage, ID3D11Shader **ppShader,
		const wchar_t *shaderType)
{
	HRESULT hr;

	*ppShader = nullptr; // Appease the static analysis gods
	hr = (_orig->*OrigCreateShader)(pShaderBytecode, BytecodeLength, pClassLinkage, ppShader);
	if (FAILED(hr))
		return hr;

	CleanupShaderMaps(*ppShader);

	// When in hunting mode, make a copy of the original binary, regardless.  This can be replaced, but we'll at least
	// have a copy for every shader seen. If we are performing any sort of deferred shader replacement,
	// such as pipline state analysis we always need to keep a copy of the original bytecode for later analysis.
	// For now the shader regex engine counts as deferred,
	// though that may change with optimisations in the future.
	if (G->hunting.hunting || !shader_regex_groups.empty()) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			ID3DBlob* blob;
			hr = D3DCreateBlob(BytecodeLength, &blob);
			if (SUCCEEDED(hr)) {
				memcpy(blob->GetBufferPointer(), pShaderBytecode, blob->GetBufferSize());
				RegisterForReload(this, *ppShader, hash, shaderType, "bin", pClassLinkage, blob, {}, L"", true);

				// Also add the original shader to the original shaders map so that if it is later replaced marking_mode = original and depth buffer filtering will work:
				if (lookup_original_shader(*ppShader) == end(G->shaders_d3d11.mOriginalShaders)) {
					// Since we are both returning *and* storing this we need to bump the refcount to 2,
					// otherwise it could get freed and we may get a crash later in RevertMissingShaders,
					// especially easy to expose with the auto shader patching engine and reverting shaders:
					(*ppShader)->AddRef();
					G->shaders_d3d11.mOriginalShaders[*ppShader] = *ppShader;
				}
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	return hr;
}

bool xxmi::d3d11::D3D11Device::NeedOriginalShader(const UINT64 hash)
{
	ShaderOverride *shaderOverride;
	ShaderOverrideMap::iterator i;

	if (G->hunting.hunting && (G->hunting.marking_mode == MarkingMode::ORIGINAL || G->config.config_reloadable || G->hunting.show_original_enabled))
		return true;

	i = lookup_shaderoverride(hash);
	if (i == G->shaders_d3d11.mShaderOverrideMap.end())
		return false;
	shaderOverride = &i->second;

	if ((shaderOverride->depth_filter == DepthBufferFilter::DEPTH_ACTIVE) ||
		(shaderOverride->depth_filter == DepthBufferFilter::DEPTH_INACTIVE)) {
		return true;
	}

	return false;
}

static void ReleaseReloadInfo(const OriginalShaderInfo &info)
{
	if (info.replacement)
		info.replacement->Release();
	if (info.byteCode)
		info.byteCode->Release();
	if (info.linkage)
		info.linkage->Release();
}

// This function ensures that a shader handle is expunged from all our shader maps.
// Ideally we would call this when the shader is released,
// but since we don't wrap or hook that call we can't do that. Instead,
// we call it just after any CreateXXXShader call - at that time we know the handle was previously invalid and is now valid, but we haven't used it yet.
//
// This is a big hammer, and we could probably cut this down,
// but I want to make very certain that we don't have any other unusual sequences that could lead to us using stale entries (e.g.
// suppose an application called XXGetShader() and retrieved a shader 3DMigoto had set,
// then later called XXSetShader() - we would look up that handle,
// and if that handle had been reused we might end up trying to replace it).
// This fixes an issue where we could sometimes mistakingly revert one shader to an unrelated shader on F10:
//
//   https://github.com/bo3b/3Dmigoto/issues/86
//
void CleanupShaderMaps(ID3D11DeviceChild *handle)
{
	if (!handle)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	{
		const ShaderMap::iterator i = lookup_shader_hash(handle);
		if (i != G->shaders_d3d11.mShaders.end()) {
			LogInfo("Shader handle %p reused, previous hash was: %016llx\n", handle, i->second);
			G->shaders_d3d11.mShaders.erase(i);
		}
	}

	{
		const ShaderReloadMap::iterator i = lookup_reloaded_shader(handle);
		if (i != G->shaders_d3d11.mReloadedShaders.end()) {
			LogInfo("Shader handle %p reused, found in mReloadedShaders\n", handle);
			ReleaseReloadInfo(i->second);
			G->shaders_d3d11.mReloadedShaders.erase(i);
		}
	}

	{
		const ShaderReplacementMap::iterator i = lookup_original_shader(handle);
		if (i != G->shaders_d3d11.mOriginalShaders.end()) {
			LogInfo("Shader handle %p reused, releasing previous original shader\n", handle);
			i->second->Release();
			G->shaders_d3d11.mOriginalShaders.erase(i);
		}
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// GetDevice() may return the device under ReShade's, so its pointer cannot be compared with the wrapped one.
// The private data that names the wrapper is the same on both.
static bool IsWrappedBy(ID3D11DeviceChild *child, const xxmi::d3d11::D3D11Device *wrapper)
{
	Microsoft::WRL::ComPtr<ID3D11Device> device;
	child->GetDevice(device.GetAddressOf());

	xxmi::d3d11::D3D11Device *owner = nullptr;
	UINT size = sizeof(owner);

	return SUCCEEDED(device->GetPrivateData(__uuidof(xxmi::d3d11::D3D11Device), &size, &owner))
		&& size == sizeof(owner) && owner == wrapper;
}

DeviceShaders TakeDeviceShaders(const xxmi::d3d11::D3D11Device *wrapper)
{
	const auto belongs = [wrapper](ID3D11DeviceChild *child) { return IsWrappedBy(child, wrapper); };

	DeviceShaders taken = xxmi::core::TakeDeviceShaders(
			G->shaders_d3d11.mOriginalShaders, G->shaders_d3d11.mReloadedShaders, wrapper, belongs);

	auto &retired = G->shaders_d3d11.retired_regex_patches;
	const auto first = std::partition(retired.begin(), retired.end(),
			[&belongs](const auto &patch) { return !belongs(patch.Get()); });

	for (auto patch = first; patch != retired.end(); ++patch)
		taken.shaders.push_back(patch->Detach());
	retired.erase(first, retired.end());

	return taken;
}

void ReleaseDeviceShaders(const DeviceShaders taken)
{
	for (const OriginalShaderInfo &info : taken.reload_infos)
		ReleaseReloadInfo(info);

	for (ID3D11DeviceChild *shader : taken.shaders)
		shader->Release();
}

// Keep the original shader around if it may be needed by a filter in a [ShaderOverride] section,
// or if hunting is enabled and either the marking_mode=original, or reload_config support is enabled
template <class ID3D11Shader,
	 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
			 __in const void *pShaderBytecode,
			 __in SIZE_T BytecodeLength,
			 __in_opt ID3D11ClassLinkage *pClassLinkage,
			 __out_opt ID3D11Shader **ppShader)
	 >
void xxmi::d3d11::D3D11Device::KeepOriginalShader(const UINT64 hash, const wchar_t *shaderType,
		ID3D11Shader *pShader,
		const void *pShaderBytecode,
		SIZE_T BytecodeLength,
		ID3D11ClassLinkage *pClassLinkage)
{
	ID3D11Shader *originalShader = nullptr;
	HRESULT hr;

	if (!NeedOriginalShader(hash))
		return;

	LogInfoW(L"    keeping original shader for filtering: %016llx-%ls\n", hash, shaderType);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		hr = (_orig->*OrigCreateShader)(pShaderBytecode, BytecodeLength, pClassLinkage, &originalShader);
		CleanupShaderMaps(originalShader);
		if (SUCCEEDED(hr))
			G->shaders_d3d11.mOriginalShaders[pShader] = originalShader;

		// Unlike the *other* code path in CreateShader that can also fill out this structure,
		// we do *not* bump the refcount on the originalShader here since we are *only* storing it,
		// not also returning it to the game.

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Whitelist bytecode sections for the bytecode hash.
// This should include any section that clearly makes the shader different from another near identical shader such that they are not compatible with one another,
// such as the bytecode itself as well as the input/output/patch constant signatures.
//
// It should not include metadata that might change for a reason other than the shader being changed.
// In particular, it should not include the compiler version (in the RDEF section),
// which may change if the developer upgrades their build environment,
// or debug information that includes the directory on the developer's machine that the shader was compiled from (in the SDBG section).
// The STAT section is also intentionally not included because it contains nothing useful.
//
// The RDEF section may arguably be useful to compromise between this and a hash of the entire shader - it includes the compiler version,
// which makes it a bad idea to hash, BUT it also includes the reflection information such as variable names,
// which arguably might be useful to distinguish between otherwise identical shaders.
// However I don't think there is much advantage of that over just hashing the full shader,
// and in some cases we might like to ignore variable name changes, so it seems best to skip it.
static const char* hash_whitelisted_sections[] = {
	"SHDR", "SHEX",         // Bytecode
	"ISGN",         "ISG1", // Input signature
	"PCSG",         "PSG1", // Patch constant signature
	"OSGN", "OSG5", "OSG1", // Output signature
};

static uint32_t hash_shader_bytecode(struct dxbc_header *header, SIZE_T BytecodeLength)
{
	uint32_t *offsets = reinterpret_cast<uint32_t*>(reinterpret_cast<char*>(header) + sizeof(struct dxbc_header));
	struct section_header *section;
	unsigned i, j;
	uint32_t hash = 0;

	if (BytecodeLength < sizeof(struct dxbc_header) + header->num_sections*sizeof(uint32_t))
		return 0;

	for (i = 0; i < header->num_sections; i++) {
		if (!xxmi::dxbc_section_fits(header, BytecodeLength, offsets[i]))
			return 0;

		section = reinterpret_cast<struct section_header*>(reinterpret_cast<char*>(header) + offsets[i]);

		for (j = 0; j < ARRAYSIZE(hash_whitelisted_sections); j++) {
			if (!strncmp(section->signature, hash_whitelisted_sections[j], 4))
				hash = crc32c_hw(hash, reinterpret_cast<char*>(section) + sizeof(struct section_header), section->size);
		}
	}

	return hash;
}

static UINT64 hash_shader(const void *pShaderBytecode, SIZE_T BytecodeLength)
{
	UINT64 hash = 0;
	struct dxbc_header *header = static_cast<struct dxbc_header *>(const_cast<void *>(pShaderBytecode));

	if (BytecodeLength < sizeof(struct dxbc_header))
		goto fnv;

	switch (G->resources.shader_hash_type) {
		case ShaderHashType::FNV:
fnv:
			hash = fnv_64_buf(pShaderBytecode, BytecodeLength);
			LogDebug("       FNV hash = %016I64x\n", hash);
			break;

		case ShaderHashType::EMBEDDED:
			// Confirmed with dx11shaderanalyse that the hash embedded in the file is as md5sum would have printed it
			// (that is - if md5sum used the same obfuscated message size padding),
			// so read it as big-endian so that we print it the same way for consistency.
			//
			// Endian bug: _byteswap_uint64 is unconditional,
			// but I don't want to pull in all of winsock just for ntohl,
			// and since we are only targetting x86... meh.
			hash = _byteswap_uint64(header->hash[0] | static_cast<UINT64>(header->hash[1]) << 32);
			LogDebug("  Embedded hash = %016I64x\n", hash);
			break;

		case ShaderHashType::BYTECODE:
			hash = hash_shader_bytecode(header, BytecodeLength);
			if (!hash)
				goto fnv;
			LogDebug("  Bytecode hash = %016I64x\n", hash);
			break;
	}

	return hash;
}

static void CacheShaderBindings(uint64_t hash, const void* pShaderBytecode, SIZE_T BytecodeLength)
{
	{
		CriticalSectionGuard(&G->locks.mShaderBindingsLock);

		if (G->shaders_d3d11.mShaderBindingsCache.find(hash) != G->shaders_d3d11.mShaderBindingsCache.end())
		{
			LogDebug("  Skipped parsing %016I64x shader bindings from bytecode (already cached).\n", hash);
			return;
		}
	}

	ShaderBindings bindings{};

	const bool parsed = get_shader_bindings_from_bytecode( pShaderBytecode, BytecodeLength, &bindings);

	{
		CriticalSectionGuard(&G->locks.mShaderBindingsLock);

		// Another thread may have inserted it while we were parsing.
		const std::pair<std::unordered_map<uint64_t, ShaderBindings>::iterator, bool > result = G->shaders_d3d11.mShaderBindingsCache.emplace(hash, std::move(bindings));

		if (!result.second)
		{
			// Another thread won the race.
			LogDebug("  Shader bindings %016I64x were cached concurrently.\n", hash);
			return;
		}

		// A failed parse still caches the empty entry, so readers find it and the parse is not repeated:
		if (!parsed)
			LogInfo("  Failed to parse %016I64x shader bindings from bytecode.\n", hash);
		else
			LogDebug("  Cached %016I64x shader bindings (parsed from bytecode).\n", hash);
	}
}

// C++ function template of common code shared by all CreateXXXShader functions:
template <class ID3D11Shader,
	 HRESULT (__stdcall ID3D11Device::*OrigCreateShader)(THIS_
			 __in const void *pShaderBytecode,
			 __in SIZE_T BytecodeLength,
			 __in_opt ID3D11ClassLinkage *pClassLinkage,
			 __out_opt ID3D11Shader **ppShader)
	 >
HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11Shader **ppShader, const wchar_t *shaderType)
{
	HRESULT hr;
	UINT64 hash;

	if (!ppShader || !pShaderBytecode) {
		// Let DX worry about the error code
		return (_orig->*OrigCreateShader)(pShaderBytecode, BytecodeLength, pClassLinkage, ppShader);
	}

	// Calculate hash
	hash = hash_shader(pShaderBytecode, BytecodeLength);

	//constexpr int iterations = 10000;
	//auto start = std::chrono::steady_clock::now();
	//for (int i = 0; i < iterations; ++i)
	//
	//{
	CacheShaderBindings(hash, pShaderBytecode, BytecodeLength);
	//}
	//
	//auto end = std::chrono::steady_clock::now();
	//const double total_ms = std::chrono::duration<double, std::milli>(end - start).count();
	//const double avg_ns = total_ms * 1'000'000.0 / iterations;
	//LogInfo("  CacheShaderBindings: %.2f ns/call (%.2f ms total, %d iterations)\n",
	//	avg_ns, total_ms, iterations);

	hr = ReplaceShaderFromShaderFixes<ID3D11Shader, OrigCreateShader>
		(hash, pShaderBytecode, BytecodeLength, pClassLinkage,
		 ppShader, shaderType);

	if (hr != S_OK) {
		hr = ProcessShaderNotFoundInShaderFixes<ID3D11Shader, OrigCreateShader>
			(hash, pShaderBytecode, BytecodeLength, pClassLinkage,
			 ppShader, shaderType);
	}

	if (hr == S_OK) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			G->shaders_d3d11.mShaders[*ppShader] = hash;
			LogDebugW(L"    %ls: handle = %p, hash = %016I64x\n", shaderType, *ppShader, hash);
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	LogDebug("  returns result = %x, handle = %p\n", hr, *ppShader);

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateVertexShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11VertexShader **ppVertexShader)
{
	LogDebug("D3D11Device::CreateVertexShader called with BytecodeLength = %Iu, handle = %p, ClassLinkage = %p\n", BytecodeLength, pShaderBytecode, pClassLinkage);

	return CreateShader<ID3D11VertexShader, &ID3D11Device::CreateVertexShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppVertexShader, L"vs");
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateGeometryShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11GeometryShader **ppGeometryShader)
{
	LogDebug("D3D11Device::CreateGeometryShader called with BytecodeLength = %Iu, handle = %p\n", BytecodeLength, pShaderBytecode);

	return CreateShader<ID3D11GeometryShader, &ID3D11Device::CreateGeometryShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppGeometryShader, L"gs");
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateGeometryShaderWithStreamOutput(const void *pShaderBytecode, const SIZE_T BytecodeLength, const D3D11_SO_DECLARATION_ENTRY *pSODeclaration, const UINT NumEntries, const UINT *pBufferStrides, const UINT NumStrides, const UINT RasterizedStream, ID3D11ClassLinkage *pClassLinkage, ID3D11GeometryShader **ppGeometryShader)
{
	LogDebug("D3D11Device::CreateGeometryShaderWithStreamOutput called.\n");

	// TODO: This is another call that can create geometry and/or vertex
	// shaders - hook them up and allow them to be overridden as well.
	//
	// Until then, a shader created here never passes through CreateShader(),
	// so it gets no hash in G->shaders_d3d11.mShaders and no cached bindings.
	// Everything keyed off that lookup passes it by: hunting never sees it,
	// and neither [ShaderOverride] nor ShaderFixes applies to it.
	// The buffers it writes are reachable from the command list as so0..3,
	// the only handle a fix has on a stream output pass.

	// TODO: Stream-output geometry shaders bypass CreateShader entirely,
	// so their bytecode is never fed into the ShaderRegex cache.
	// Route this through CreateShader,
	// or at least hash + shader_regex_cache lookup/save,
	// so cache rebuilding covers stream-output shaders too.

	const HRESULT hr = _orig->CreateGeometryShaderWithStreamOutput(pShaderBytecode, BytecodeLength, pSODeclaration,
		NumEntries, pBufferStrides, NumStrides, RasterizedStream, pClassLinkage, ppGeometryShader);
	LogDebug("  returns result = %x, handle = %p\n", hr, (ppGeometryShader ? *ppGeometryShader : nullptr));

	return hr;
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreatePixelShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11PixelShader **ppPixelShader)
{
	LogDebug("D3D11Device::CreatePixelShader called with BytecodeLength = %Iu, handle = %p, ClassLinkage = %p\n", BytecodeLength, pShaderBytecode, pClassLinkage);

	return CreateShader<ID3D11PixelShader, &ID3D11Device::CreatePixelShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppPixelShader, L"ps");
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateHullShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11HullShader **ppHullShader)
{
	LogDebug("D3D11Device::CreateHullShader called with BytecodeLength = %Iu, handle = %p\n", BytecodeLength, pShaderBytecode);

	return CreateShader<ID3D11HullShader, &ID3D11Device::CreateHullShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppHullShader, L"hs");
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateDomainShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11DomainShader **ppDomainShader)
{
	LogDebug("D3D11Device::CreateDomainShader called with BytecodeLength = %Iu, handle = %p\n", BytecodeLength, pShaderBytecode);

	return CreateShader<ID3D11DomainShader, &ID3D11Device::CreateDomainShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppDomainShader, L"ds");
}

HRESULT STDMETHODCALLTYPE xxmi::d3d11::D3D11Device::CreateComputeShader(const void *pShaderBytecode, const SIZE_T BytecodeLength, ID3D11ClassLinkage *pClassLinkage, ID3D11ComputeShader **ppComputeShader)
{
	LogDebug("D3D11Device::CreateComputeShader called with BytecodeLength = %Iu, handle = %p\n", BytecodeLength, pShaderBytecode);

	return CreateShader<ID3D11ComputeShader, &ID3D11Device::CreateComputeShader>
			(pShaderBytecode, BytecodeLength, pClassLinkage, ppComputeShader, L"cs");
}
