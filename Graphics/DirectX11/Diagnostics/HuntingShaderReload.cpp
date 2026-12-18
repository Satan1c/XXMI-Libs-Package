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

///////////////////////////////////////////////////////////////////////////////

// Custom #include handler used to track which shaders need to be reloaded after an included file is modified.
// Doco for the ID3DInclude interface:
//
//   https://docs.microsoft.com/en-us/windows/desktop/api/d3dcommon/nn-d3dcommon-id3dinclude https://docs.microsoft.com/en-us/windows/desktop/direct3d11/d3d11-graphics-programming-guide-effects-compile#searching-for-include-files https://docs.microsoft.com/en-us/windows/desktop/api/d3dcompiler/nf-d3dcompiler-d3dcompile

MigotoIncludeHandler::MigotoIncludeHandler(const char *path)
{
	LogDebug("      MigotoIncludeHandler %p for \"%s\"\n", this, path);
	push_dir(path);
}

// This tracks any directories mentioned when including files, so that files in those directories can include other files relative to themselves rather than having to specify the include path relative to the initial source file.
// For backwards compatibility with D3D_COMPILE_STANDARD_FILE_INCLUDE this has to be enabled in the d3dx.ini
//
// The Open() and Close() calls work like a stack - if a includes b and c, and b includes d then we would see Open(b),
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
	// We can't simply default to the sensible behaviour, because there are some contrived scenarios where it might change behaviour,
	// e.g.
	//
	// a: #include "b/c" b/c: #include "d" Where d exists in both the root and b.
	//
	// Sensibly we would want to include "b/d", but the standard include handler would include "d" from the root instead.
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
		// I'm not a huge fan of this since we do not control the CWD and some games are known to use different working directories on different editions
		// (e.g. FC4 / FCPrimal Steam vs UPlay), so we disallow this if recursive_include is enabled as that already disables backwards compatibility.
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

// Compile a new shader from  HLSL text input, and report on errors if any.
// Return the binary blob of pCode to be activated with CreateVertexShader or CreatePixelShader.
// If the timeStamp has not changed from when it was loaded, skip the recompile, and return false as not an  error, but skipped.  On actual errors, return true so that we bail out.

// Compile example taken from: http://msdn.microsoft.com/en-us/library/windows/desktop/hh968107(v=vs.85).aspx

static bool RegenerateShader(wchar_t *shaderFixPath, wchar_t *fileName, const char *shaderModel, 
	UINT64 hash, wstring shaderType, ID3DBlob *origByteCode,
	__out FILETIME* timeStamp, __out wstring &headerLine, _Outptr_ ID3DBlob** pCode, string *errText)
{
	*pCode = nullptr;
	wchar_t fullName[MAX_PATH];
	char apath[MAX_PATH];
	swprintf_s(fullName, MAX_PATH, L"%s\\%s", shaderFixPath, fileName);

	WarnIfConflictingShaderExists(fullName);

	HANDLE f = CreateFile(fullName, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE)
	{
		LogInfo("    ReloadShader shader not found: %ls\n", fullName);

		return true;
	}


	DWORD srcDataSize = GetFileSize(f, 0);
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
	if (!CompareFileTime(timeStamp, &curFileTime))
	{
		return false;
	}
	*timeStamp = curFileTime;

	// Now that we are sure to be reloading, let's see if it's an ASM file and assemble instead.
	ID3DBlob* pByteCode = nullptr;
	
	if (wcsstr(fileName, L"_replace"))
	{
		LogInfo("   >Replacement shader found. Re-Loading replacement HLSL code from %ls\n", fileName);
		LogInfo("    Reload source code loaded. Size = %d\n", srcDataSize);
		LogInfo("    compiling replacement HLSL code with shader model %s\n", shaderModel);

		// TODO: Add #defines for IniParams

		ID3DBlob* pErrorMsgs = nullptr;
		// Pass the real filename and use the standard include handler so that #include will work with a relative path from the shader itself.
		// Later we could add a custom include handler to track dependencies so that we can make reloading work better when using includes:
		wcstombs(apath, fullName, MAX_PATH);
		MigotoIncludeHandler include_handler(apath);
		HRESULT ret = D3DCompile(srcData.data(), srcDataSize, apath, 0,
				G->shaders.recursive_include == -1 ? D3D_COMPILE_STANDARD_FILE_INCLUDE : &include_handler,
			"main", shaderModel, D3DCOMPILE_OPTIMIZATION_LEVEL3, 0, &pByteCode, &pErrorMsgs);

		LogInfo("    compile result for replacement HLSL shader: %x\n", ret);

		if (pErrorMsgs)
		{
			LPVOID errMsg = pErrorMsgs->GetBufferPointer();
			SIZE_T errSize = pErrorMsgs->GetBufferSize();
			LogInfo("--------------------------------------------- BEGIN ---------------------------------------------\n");
			if (FAILED(ret))
			{
				// If there are errors they go to the overlay
				LogOverlay(LOG_NOTICE, "%*s\n", errSize, errMsg);
			}
			else if (LogFile)
			{
				// If there are only warnings they go to the log file, because it's too noisy to send all these to the overlay.
				fwrite(errMsg, 1, errSize - 1, LogFile);
			}
			LogInfo("---------------------------------------------- END ----------------------------------------------\n");
			if (errText)
				*errText = string((char*)pErrorMsgs->GetBufferPointer(), pErrorMsgs->GetBufferSize() - 1);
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
			// Treat parse errors on shader reload as fatal since there should be a shaderhacker at the keyboard ready to fix their bugs.
			byteCode = AssembleFluganWithOptionalSignatureParsing(&srcData, G->shaders.assemble_signature_comments, &byteCode);
		}
		catch (const exception &e)
		{
			LogOverlay(LOG_NOTICE, "Error assembling %S: %s\n",
					fileName, e.what());
			return true;
		}

		// Since the re-assembly worked, let's make it the active shader code.
		HRESULT ret = D3DCreateBlob(byteCode.size(), &pByteCode);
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


// Strategy: When the user hits F10 as the reload key, we want to reload all of the hand-patched shaders in the ShaderFixes folder, and make them live in game.  That will allow the user to test out fixes on the 
//	HLSL .txt files and do live experiments with fixes.  This makes it easier to figure things out.
//	To do that, we need to patch what is being sent to VSSetShader and PSSetShader, as they get activated in game.  Since the original shader is already on the GPU from CreateVertexShader and CreatePixelShader,
//	we need to override it on the fly. We cannot change what the game originally sent as the shader request,
//	nor their storage location, because we cannot guarantee that they didn't make a copy and use it. So, the item to go on is the ID3D11VertexShader* that the game received back from CreateVertexShader and will thus use to activate it with VSSetShader.
//	To do the override, we've made a new Map that maps the original ID3D11VertexShader* to the new one, and in VSSetShader, we will look for a map match, and if we find it, we'll apply the override of the newly loaded shader.
//	Here in ReloadShader, we need to set up to make that possible, by filling in the mReloadedVertexShaders map with <old,new>. In this spot, we have been notified by the user via F10 or whatever input that they want the shaders reloaded. We need to take each shader hlsl.txt file, recompile it, call CreateVertexShader on it to make it available in the GPU, and save the new ID3D11VertexShader* in our <old,new> map. We get the old ID3D11VertexShader* reference by looking that up in the complete mVertexShaders map, by using the hash number we can get from the file name itself.
//	Notably, if the user does multiple iterations, we'll still only use the same number of overrides, because the map will replace the last one. This probably does leak vertex shaders on the GPU though.

// Todo: this is not a particularly good spot for the routine.  Need to move these compile/dissassemble routines
//	including those in Direct3D11Device.h into a separate file and include a .h file.
//	This routine plagarized from ReplaceShaders.

// Reload all of the patched shaders from the ShaderFixes folder, and add them to the override map,
// so that the new version will be used at VSSetShader and PSSetShader. File names are uniform in the form:
// 3c69e169edc8cd5f-ps_replace.txt

bool ReloadShader(wchar_t *shaderPath, wchar_t *fileName, xxmi::d3d11::D3D11Device *device, string *errText)
{
	UINT64 hash;
	ShaderOverrideMap::iterator override;
	ID3D11DeviceChild* oldShader = nullptr;
	ID3D11DeviceChild* replacement = nullptr;
	ID3D11ClassLinkage* classLinkage;
	ID3DBlob* shaderCode;
	string shaderModel;
	wstring shaderType;		// "vs", "ps", "cs" maybe "gs"
	wstring headerLine;		// First line of the HLSL file.
	FILETIME timeStamp;
	HRESULT hr = E_FAIL;
	bool rc = true;

	// Extract hash from first 16 characters of file name so we can look up details by hash
	wstring ws = fileName;
	hash = stoull(ws.substr(0, 16), nullptr, 16);

	// This is probably unnecessary, because we modify already existing map entries, but for consistency,
	// we'll wrap this.
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	// Find the original shader bytecode in the mReloadedShaders Map. This map contains entries for all shaders from the ShaderFixes and ShaderCache folder, and can also include .bin files that were loaded directly.
	// We include ShaderCache because that allows moving files into ShaderFixes as they are identified.
	// This needs to use the value to find the key, so a linear search.
	// It's notable that the map can contain multiple copies of the same hash, used for different visual items, but with same original code.  We need to update all copies.
	for (pair<ID3D11DeviceChild *, OriginalShaderInfo> iter : G->shaders_d3d11.mReloadedShaders)
	{
		if (iter.second.hash == hash)
		{
			oldShader = iter.first;
			classLinkage = iter.second.linkage;
			shaderModel = iter.second.shaderModel;
			shaderType = iter.second.shaderType;
			timeStamp = iter.second.timeStamp;
			shaderCode = iter.second.byteCode;

			// If we didn't find an original shader, that is OK, because it might not have been loaded yet.
			// Just skip it in that case, because the new version will be loaded when it is used.
			if (oldShader == nullptr)
			{
				LogInfo("> failed to find original shader in mReloadedShaders: %ls\n", fileName);
				continue;
			}

			// Is there a good reason we are operating on a copy of the map and not the original?
			// Took me a while to work out why this wasn't working: iter.second.found = true;
			//   -DarkStarSword Not a _good_ reason, but I was worried about breaking something I didn't understand, 
			// if I were to modify the original. Too many moving parts for me, no good way to test regressions.
			//   -bo3b
			G->shaders_d3d11.mReloadedShaders[oldShader].found = true;

			// Check if the user has overridden the shader model:
			ShaderOverrideMap::iterator override = lookup_shaderoverride(hash);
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
			if (!RegenerateShader(shaderPath, fileName, shaderModel.c_str(), hash, shaderType, shaderCode, &timeStamp, headerLine, &pShaderBytecode, errText))
				continue;

			// If we compiled but got nothing, that's a fatal error we need to report.
			if (pShaderBytecode == nullptr)
				goto err;

			// Update timestamp, since we have an edited file.
			G->shaders_d3d11.mReloadedShaders[oldShader].timeStamp = timeStamp;
			G->shaders_d3d11.mReloadedShaders[oldShader].infoText = headerLine;

			replacement = nullptr;
			// This needs to call the real CreateVertexShader, not our wrapped version
			if (shaderType.compare(L"vs") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreateVertexShader(pShaderBytecode->GetBufferPointer(), pShaderBytecode->GetBufferSize(), classLinkage,
					(ID3D11VertexShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			else if (shaderType.compare(L"ps") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreatePixelShader(pShaderBytecode->GetBufferPointer(), pShaderBytecode->GetBufferSize(), classLinkage,
					(ID3D11PixelShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			else if (shaderType.compare(L"cs") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreateComputeShader(pShaderBytecode->GetBufferPointer(),
					pShaderBytecode->GetBufferSize(), classLinkage, (ID3D11ComputeShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			else if (shaderType.compare(L"gs") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreateGeometryShader(pShaderBytecode->GetBufferPointer(),
					pShaderBytecode->GetBufferSize(), classLinkage, (ID3D11GeometryShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			else if (shaderType.compare(L"hs") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreateHullShader(pShaderBytecode->GetBufferPointer(),
					pShaderBytecode->GetBufferSize(), classLinkage, (ID3D11HullShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			else if (shaderType.compare(L"ds") == 0)
			{
				hr = device->GetPassThroughOrigDevice1()->CreateDomainShader(pShaderBytecode->GetBufferPointer(),
					pShaderBytecode->GetBufferSize(), classLinkage, (ID3D11DomainShader**)&replacement);
				CleanupShaderMaps(replacement);
			}
			if (FAILED(hr))
				goto err;


			// If we have an older reloaded shader, let's release it to avoid a memory leak.  This only happens after 1st reload.
			// New shader is loaded on GPU and ready to be used as override in VSSetShader or PSSetShader
			if (G->shaders_d3d11.mReloadedShaders[oldShader].replacement != nullptr)
				G->shaders_d3d11.mReloadedShaders[oldShader].replacement->Release();
			G->shaders_d3d11.mReloadedShaders[oldShader].replacement = replacement;

			// We do *not* replace the byteCode in the ReloadedShaders map, since that is used in future CopyToFixes and ShaderRegex which needs the original bytecode - this was the cause of our duplicate StereoParams bug.

			// Any shaders that we load from disk are no longer candidates for auto patching:
			G->shaders_d3d11.mReloadedShaders[oldShader].deferred_replacement_candidate = false;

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

// If a shader no longer exists in ShaderFixes, point it back to the original shader so that the replaced shaders are consistent with those in ShaderFixes.
// Especially useful if the decompiler creates a rendering issue in a shader we actually don't need so we don't need to restart the game.
static void RevertMissingShaders()
{
	ID3D11DeviceChild* replacement = nullptr;
	ShaderReloadMap::iterator i;

	for (i = G->shaders_d3d11.mReloadedShaders.begin(); i != G->shaders_d3d11.mReloadedShaders.end(); i++) {
		if (i->second.found)
			continue;

		ShaderReplacementMap::iterator j = G->shaders_d3d11.mOriginalShaders.find(i->first);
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
		i->second.timeStamp = { 0 };
		i->second.infoText.clear();

		// Any shaders that we revert become candidates for auto patching. Elsewhere, when reloading the config we also clear the processed flag so that any updated patterns in the ini will be [re]applied:
		i->second.deferred_replacement_candidate = true;
	}
}

// Now that we are adding ASM files to the mix, we need to decide who gets precedence.
// Given that an ASM file is possibly being used as the more sure approach for a given file, it makes sense to give ASM files precedence, if both files are there.
// Using the '*' for file match will allow anything with _replace or with no tail to be found.  Since these will use name order, the no tail asm file will come after
// the hlsl file and replace it.  This dual file scenario is expected to be rare, so
// not doing anything heroic here to avoid that double load.

void ReloadFixes(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

	if (!device)
		return;

	LogInfo("> reloading *_replace.txt fixes from ShaderFixes\n");

	if (G->shaders.SHADER_PATH[0])
	{
		bool success = true;
		WIN32_FIND_DATA findFileData;
		wchar_t fileName[MAX_PATH];

		// Clears any notices currently displayed on the overlay. This ensures that any notices that haven't timed out yet
		// (e.g. from a previous failed reload attempt) are removed so that the only messages displayed will be relevant to the current reload attempt.
		//
		// The config reload is separate and will also attempt to clear old notices - ClearNotices() itself will ensure that only the first one of these actually takes effect in the current frame.
		ClearNotices();

		for (ShaderReloadMap::iterator iter = G->shaders_d3d11.mReloadedShaders.begin(); iter != G->shaders_d3d11.mReloadedShaders.end(); iter++)
			iter->second.found = false;

		RebuildShaderFixesIndex();

		// Strict file name format, to allow renaming out of the way.
		// "00aa7fa12bbf66b3-ps_replace.txt" or "00aa7fa12bbf66b3-vs.txt" Will still blow up if the first characters are not hex.
		swprintf_s(fileName, MAX_PATH, L"%ls\\????????????????-??*.txt", G->shaders.SHADER_PATH);
		HANDLE hFind = FindFirstFile(fileName, &findFileData);
		if (hFind != INVALID_HANDLE_VALUE)
		{
			do {
				success = ReloadShader(G->shaders.SHADER_PATH, findFileData.cFileName, device, nullptr) && success;
			} while (FindNextFile(hFind, &findFileData));
			FindClose(hFind);
		}

		// Any shaders in the map not visited, we want to revert back to original. We do this even if a shader failed,
		// because we should still revert other shaders.
		RevertMissingShaders();

		if (success)
		{
			LogOverlay(LOG_INFO, "> successfully reloaded shaders from ShaderFixes\n");
		}
		else
		{
			LogOverlay(LOG_WARNING, "> FAILED to reload shaders from ShaderFixes\n");
			BeepFailure();
		}
	}
}
