#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/util.h"
#include "Graphics/DirectX11/Ini/Sections.h"
#include "Graphics/DirectX11/Shaders/ShaderIncludeFiles.h"
#include "Core/Text.h"
#include "Core/ShaderText.h"

#include <D3DCompiler.h>

CustomShader::CustomShader() :
	vs_override(false), hs_override(false), ds_override(false),
	gs_override(false), ps_override(false), cs_override(false),
	vs(nullptr), hs(nullptr), ds(nullptr), gs(nullptr), ps(nullptr), cs(nullptr),
	vs_bytecode(nullptr), hs_bytecode(nullptr), ds_bytecode(nullptr),
	gs_bytecode(nullptr), ps_bytecode(nullptr), cs_bytecode(nullptr),
	blend_override(0), blend_state(nullptr),
	blend_sample_mask(0xffffffff), blend_sample_mask_merge_mask(0xffffffff),
	depth_stencil_override(0), depth_stencil_state(nullptr),
	stencil_ref(0), stencil_ref_mask(~0),
	rs_override(0), rs_state(nullptr),
	topology(D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED),
	writes_compute_slots(false),
	substantiated(false),
	warned_state_not_created(false),
	max_executions_per_frame(0),
	frame_no(0),
	executions_this_frame(0),
	sampler_override(0),
	sampler_state(nullptr),
	compile_flags(D3DCompileFlags::OPTIMIZATION_LEVEL3)
{
	int i;

	for (i = 0; i < 4; i++) {
		blend_factor[i] = 1.0f;
		blend_factor_merge_mask[i] = ~0;
	}
}

CustomShader::~CustomShader()
{
	if (vs)
		vs->Release();

	if (hs)
		hs->Release();

	if (ds)
		ds->Release();

	if (gs)
		gs->Release();

	if (ps)
		ps->Release();

	if (cs)
		cs->Release();

	if (blend_state)
		blend_state->Release();

	if (depth_stencil_state)
		depth_stencil_state->Release();

	if (rs_state)
		rs_state->Release();

	if (vs_bytecode)
		vs_bytecode->Release();

	if (hs_bytecode)
		hs_bytecode->Release();

	if (ds_bytecode)
		ds_bytecode->Release();

	if (gs_bytecode)
		gs_bytecode->Release();

	if (ps_bytecode)
		ps_bytecode->Release();

	if (cs_bytecode)
		cs_bytecode->Release();

	if (sampler_state)
		sampler_state->Release();
}

static bool load_cached_shader(FILETIME hlsl_timestamp, const wchar_t *cache_path, ID3DBlob **ppBytecode)
{
	FILETIME cache_timestamp;
	xxmi::core::ShaderIncludeList includes;
	HANDLE f_cache;
	DWORD filesize, readsize;

	f_cache = CreateFile(cache_path, GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f_cache == INVALID_HANDLE_VALUE)
		return false;

	if (!GetFileTime(f_cache, nullptr, nullptr, &cache_timestamp)
	 || CompareFileTime(&hlsl_timestamp, &cache_timestamp)
	 || !CachedShaderIncludesUnchanged(cache_path, &includes)) {
		LogInfo("    Discarding stale cached shader: %S\n", cache_path);
		goto err_close;
	}

	filesize = GetFileSize(f_cache, 0);
	if (filesize == INVALID_FILE_SIZE) {
		LogInfo("    Error getting cached shader size\n");
		goto err_close;
	}
	if (FAILED(D3DCreateBlob(filesize, ppBytecode))) {
		LogInfo("    D3DCreateBlob failed\n");
		goto err_close;
	}

	if (!ReadFile(f_cache, (*ppBytecode)->GetBufferPointer(), static_cast<DWORD>((*ppBytecode)->GetBufferSize()), &readsize, 0)
			|| readsize != filesize) {
		LogInfo("    Error reading cached shader\n");
		goto err_free;
	}

	LogInfo("    Loaded cached shader: %S\n", cache_path);
	CloseHandle(f_cache);
	return true;

err_free:
	(*ppBytecode)->Release();
	*ppBytecode = nullptr;
err_close:
	CloseHandle(f_cache);
	return false;
}

static const D3D_SHADER_MACRO vs_macros[] = { "VERTEX_SHADER", "", nullptr, nullptr };
static const D3D_SHADER_MACRO hs_macros[] = { "HULL_SHADER", "", nullptr, nullptr };
static const D3D_SHADER_MACRO ds_macros[] = { "DOMAIN_SHADER", "", nullptr, nullptr };
static const D3D_SHADER_MACRO gs_macros[] = { "GEOMETRY_SHADER", "", nullptr, nullptr };
static const D3D_SHADER_MACRO ps_macros[] = { "PIXEL_SHADER", "", nullptr, nullptr };
static const D3D_SHADER_MACRO cs_macros[] = { "COMPUTE_SHADER", "", nullptr, nullptr };

// Prefers the file next to the config it came from, then falls back to the install directory.
// An empty result means the path is unusable and a warning has been shown.
static wstring resolve_shader_path(const wchar_t *filename, const wstring &namespace_path, const wchar_t *section)
{
	wstring path = find_file_beside_ini(namespace_path, filename, section);
	if (!path.empty())
		return path;

	if (install_directory().empty()) {
		LogOverlay(LOG_DIRE, "CustomShader::compile: GetModuleFileName failed\n");
		return {};
	}

	path = install_path({ filename });
	if (!check_path_length(path, L"custom shader"))
		return {};

	return path;
}

// Empty when the cache file name would not fit, so the shader is compiled without a cache.
static wstring cache_file_path(const wstring &shader_path, const char *shader_model, UINT flags)
{
	wchar_t suffix[32];
	swprintf_s(suffix, L".%S.%x.bin", shader_model, flags);

	wstring path(xxmi::without_extension(shader_path));
	path += suffix;

	if (!check_path_length(path, L"cached shader"))
		return {};

	return path;
}

// This is similar to the other compile routines,
// but still distinct enough to get it's own function for now - TODO: Refactor out the common code
bool CustomShader::compile(char type, wchar_t *filename, const wstring *wname, const wstring *namespace_path)
{
	wstring wpath, cache_path;
	string apath;
	HANDLE f;
	DWORD srcDataSize, readSize;
	vector<char> srcData;
	HRESULT hr;
	char shaderModel[7];
	ID3DBlob **ppBytecode = nullptr;
	ID3DBlob *pErrorMsgs = nullptr;
	const D3D_SHADER_MACRO *macros = nullptr;
	FILETIME timestamp;
	xxmi::core::ShaderIncludeList includes;

	LogInfo("  %cs=%S\n", type, filename);

	switch (xxmi::core::shader_stage_from_letter(type)) {
		case xxmi::core::ShaderStage::VS:
			ppBytecode = &vs_bytecode;
			macros = vs_macros;
			vs_override = true;
			break;
		case xxmi::core::ShaderStage::HS:
			ppBytecode = &hs_bytecode;
			macros = hs_macros;
			hs_override = true;
			break;
		case xxmi::core::ShaderStage::DS:
			ppBytecode = &ds_bytecode;
			macros = ds_macros;
			ds_override = true;
			break;
		case xxmi::core::ShaderStage::GS:
			ppBytecode = &gs_bytecode;
			macros = gs_macros;
			gs_override = true;
			break;
		case xxmi::core::ShaderStage::PS:
			ppBytecode = &ps_bytecode;
			macros = ps_macros;
			ps_override = true;
			break;
		case xxmi::core::ShaderStage::CS:
			ppBytecode = &cs_bytecode;
			macros = cs_macros;
			cs_override = true;
			break;
		default:
			// Should not happen
			LogOverlay(LOG_DIRE, "CustomShader::compile: invalid shader type\n");
			goto err;
	}

	// Special value to unbind the shader instead:
	if (!_wcsicmp(filename, L"null"))
		return false;

	// If this section was not in the main d3dx.ini,
	// look for a file relative to the config it came from first,
	// then try relative to the 3DMigoto directory:
	wpath = resolve_shader_path(filename, *namespace_path, wname->c_str());
	if (wpath.empty())
		goto err;

	f = CreateFile(wpath.c_str(), GENERIC_READ, FILE_SHARE_READ, 0, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (f == INVALID_HANDLE_VALUE) {
		LogOverlayW(LOG_WARNING, L"Shader not found: %ls\n", wpath.c_str());
		goto err;
	}

	// Currently always using shader model 5, could allow this to be overridden in the future:
	_snprintf_s(shaderModel, 7, 7, "%cs_5_0", type);

	// XXX: If we allow the compilation to be customised further (e.g. with
	// addition preprocessor defines), make the cache filename unique for each possible combination
	cache_path = cache_file_path(wpath, shaderModel, static_cast<UINT>(compile_flags));

	GetFileTime(f, nullptr, nullptr, &timestamp);
	if (!cache_path.empty() && load_cached_shader(timestamp, cache_path.c_str(), ppBytecode)) {
		CloseHandle(f);
		return false;
	}

	srcDataSize = GetFileSize(f, 0);
	if (srcDataSize == INVALID_FILE_SIZE) {
		LogInfo("    Error getting HLSL file size\n");
		goto err_close;
	}
	srcData.resize(srcDataSize);

	if (!ReadFile(f, srcData.data(), srcDataSize, &readSize, 0)
			|| srcDataSize != readSize) {
		LogInfo("    Error reading HLSL file\n");
		goto err_close;
	}
	CloseHandle(f);

	// TODO: Add #defines for IniParams. Define a macro
	// for the type of shader, and maybe allow more defines to be specified in the ini

	// Pass the real filename and use the standard include handler,
	// so that #include will work with a relative path from the shader itself.
	apath = ShaderSourceName(wpath);
	{
		MigotoIncludeHandler include_handler(apath.c_str());
		hr = D3DCompile(srcData.data(), srcDataSize, apath.c_str(), macros,
			G->shaders.recursive_include == -1 ? D3D_COMPILE_STANDARD_FILE_INCLUDE : &include_handler,
			"main", shaderModel, static_cast<UINT>(compile_flags), 0, ppBytecode, &pErrorMsgs);
		includes = include_handler.files();
	}

	if (pErrorMsgs) {
		LPVOID errMsg = pErrorMsgs->GetBufferPointer();
		const SIZE_T errSize = pErrorMsgs->GetBufferSize();
		LogInfo("--------------------------------------------- BEGIN ---------------------------------------------\n");
		LogOverlay(LOG_NOTICE, "%.*s\n", static_cast<int>(errSize), errMsg);
		LogInfo("---------------------------------------------- END ----------------------------------------------\n");
		pErrorMsgs->Release();
	}

	if (FAILED(hr)) {
		LogOverlayW(LOG_WARNING, L"Error compiling custom shader %ls\n", wpath.c_str());
		goto err;
	}

	if (G->shaders.CACHE_SHADERS && !cache_path.empty()) {
		FILE *fw;

		wfopen_ensuring_access(&fw, cache_path.c_str(), L"wb");
		if (fw) {
			LogInfo("    Storing compiled shader to %S\n", cache_path.c_str());
			fwrite((*ppBytecode)->GetBufferPointer(), 1, (*ppBytecode)->GetBufferSize(), fw);
			fclose(fw);

			ValidateCachedShader(cache_path.c_str(), &timestamp, includes);
		} else
			LogInfo("    Error writing compiled shader to %S\n", cache_path.c_str());
	}

	return false;
err_close:
	CloseHandle(f);
err:
	return true;
}

void CustomShader::check_state_created(const HRESULT hr, const wchar_t *state_name)
{
	if (SUCCEEDED(hr) || warned_state_not_created)
		return;

	warned_state_not_created = true;
	LogOverlayW(LOG_WARNING, L"Failed to create the %ls state (hr=0x%08lX), so the section does not set it\n - [%ls]\n",
			state_name, static_cast<unsigned long>(hr), command_list.ini_section.c_str());
}

void CustomShader::substantiate(ID3D11Device *mOrigDevice1)
{
	if (substantiated)
		return;
	substantiated = true;

	if (vs_bytecode) {
		mOrigDevice1->CreateVertexShader(vs_bytecode->GetBufferPointer(), vs_bytecode->GetBufferSize(), nullptr, &vs);
		CleanupShaderMaps(vs);
		vs_bytecode->Release();
		vs_bytecode = nullptr;
	}

	if (hs_bytecode) {
		mOrigDevice1->CreateHullShader(hs_bytecode->GetBufferPointer(), hs_bytecode->GetBufferSize(), nullptr, &hs);
		CleanupShaderMaps(hs);
		hs_bytecode->Release();
		hs_bytecode = nullptr;
	}

	if (ds_bytecode) {
		mOrigDevice1->CreateDomainShader(ds_bytecode->GetBufferPointer(), ds_bytecode->GetBufferSize(), nullptr, &ds);
		CleanupShaderMaps(ds);
		ds_bytecode->Release();
		ds_bytecode = nullptr;
	}

	if (gs_bytecode) {
		mOrigDevice1->CreateGeometryShader(gs_bytecode->GetBufferPointer(), gs_bytecode->GetBufferSize(), nullptr, &gs);
		CleanupShaderMaps(gs);
		gs_bytecode->Release();
		gs_bytecode = nullptr;
	}

	if (ps_bytecode) {
		mOrigDevice1->CreatePixelShader(ps_bytecode->GetBufferPointer(), ps_bytecode->GetBufferSize(), nullptr, &ps);
		CleanupShaderMaps(ps);
		ps_bytecode->Release();
		ps_bytecode = nullptr;
	}

	if (cs_bytecode) {
		mOrigDevice1->CreateComputeShader(cs_bytecode->GetBufferPointer(), cs_bytecode->GetBufferSize(), nullptr, &cs);
		CleanupShaderMaps(cs);
		cs_bytecode->Release();
		cs_bytecode = nullptr;
	}

	if (blend_override == 1) // 2 will merge the blend state at draw time
		check_state_created(mOrigDevice1->CreateBlendState(&blend_desc, &blend_state), L"blend");

	if (depth_stencil_override == 1) // 2 will merge depth/stencil state at draw time
		check_state_created(mOrigDevice1->CreateDepthStencilState(&depth_stencil_desc, &depth_stencil_state), L"depth stencil");

	if (rs_override == 1) // 2 will merge rasterizer state at draw time
		check_state_created(mOrigDevice1->CreateRasterizerState(&rs_desc, &rs_state), L"rasterizer");

	if (sampler_override == 1)
		check_state_created(mOrigDevice1->CreateSamplerState(&sampler_desc, &sampler_state), L"sampler");
}

// Similar to memcpy, but also takes a mask.
// Any bits in the mask that are set to 0 will be unchanged in the destination,
// while bits that are set to 1 will be copied from the source buffer.
static void memcpy_masked_merge(void *dest, void *src, void *mask, size_t n)
{
	char *c_dest = static_cast<char*>(dest);
	char *c_src = static_cast<char*>(src);
	char *c_mask = static_cast<char*>(mask);
	size_t i;

	for (i = 0; i < n; i++)
		c_dest[i] = c_dest[i] & ~c_mask[i] | c_src[i] & c_mask[i];
}

void CustomShader::merge_blend_states(ID3D11BlendState *src_state, const FLOAT src_blend_factor[4], UINT src_sample_mask, ID3D11Device *mOrigDevice1)
{
	D3D11_BLEND_DESC src_desc;
	int i;

	if (blend_override != 2)
		return;

	if (blend_state)
		blend_state->Release();
	blend_state = nullptr;

	if (src_state) {
		src_state->GetDesc(&src_desc);
	} else {
		// There is no state set, so DX will be using defaults.
		// Set the source description to the defaults so the merge will still work as expected:
		src_desc.AlphaToCoverageEnable = FALSE;
		src_desc.IndependentBlendEnable = FALSE;
		for (i = 0; i < 8; i++) {
			src_desc.RenderTarget[i].BlendEnable = FALSE;
			src_desc.RenderTarget[i].SrcBlend = D3D11_BLEND_ONE;
			src_desc.RenderTarget[i].DestBlend = D3D11_BLEND_ZERO;
			src_desc.RenderTarget[i].BlendOp = D3D11_BLEND_OP_ADD;
			src_desc.RenderTarget[i].SrcBlendAlpha = D3D11_BLEND_ONE;
			src_desc.RenderTarget[i].DestBlendAlpha = D3D11_BLEND_ZERO;
			src_desc.RenderTarget[i].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			src_desc.RenderTarget[i].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		}
	}

	memcpy_masked_merge(&blend_desc, &src_desc, &blend_mask, sizeof(D3D11_BLEND_DESC));

	for (i = 0; i < 4; i++) {
		if (blend_factor_merge_mask[i])
			blend_factor[i] = src_blend_factor[i];
	}
	blend_sample_mask = blend_sample_mask & ~blend_sample_mask_merge_mask | src_sample_mask & blend_sample_mask_merge_mask;

	check_state_created(mOrigDevice1->CreateBlendState(&blend_desc, &blend_state), L"blend");
}

void CustomShader::merge_depth_stencil_states(ID3D11DepthStencilState *src_state, UINT src_stencil_ref, ID3D11Device *mOrigDevice1)
{
	D3D11_DEPTH_STENCIL_DESC src_desc;

	if (depth_stencil_override != 2)
		return;

	if (depth_stencil_state)
		depth_stencil_state->Release();
	depth_stencil_state = nullptr;

	if (src_state) {
		src_state->GetDesc(&src_desc);
	} else {
		// There is no state set, so DX will be using defaults.
		// Set the source description to the defaults so the merge will still work as expected:
		src_desc.DepthEnable = TRUE;
		src_desc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		src_desc.DepthFunc = D3D11_COMPARISON_LESS;
		src_desc.StencilEnable = FALSE;
		src_desc.StencilReadMask = D3D11_DEFAULT_STENCIL_READ_MASK;
		src_desc.StencilWriteMask = D3D11_DEFAULT_STENCIL_WRITE_MASK;
		src_desc.FrontFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
		src_desc.FrontFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
		src_desc.FrontFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
		src_desc.FrontFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
		src_desc.BackFace.StencilFunc = D3D11_COMPARISON_ALWAYS;
		src_desc.BackFace.StencilDepthFailOp = D3D11_STENCIL_OP_KEEP;
		src_desc.BackFace.StencilPassOp = D3D11_STENCIL_OP_KEEP;
		src_desc.BackFace.StencilFailOp = D3D11_STENCIL_OP_KEEP;
	}

	memcpy_masked_merge(&depth_stencil_desc, &src_desc, &depth_stencil_mask, sizeof(D3D11_DEPTH_STENCIL_DESC));
	stencil_ref = stencil_ref & ~stencil_ref_mask | src_stencil_ref & stencil_ref_mask;

	check_state_created(mOrigDevice1->CreateDepthStencilState(&depth_stencil_desc, &depth_stencil_state), L"depth stencil");
}

void CustomShader::merge_rasterizer_states(ID3D11RasterizerState *src_state, ID3D11Device *mOrigDevice1)
{
	D3D11_RASTERIZER_DESC src_desc;

	if (rs_override != 2)
		return;

	if (rs_state)
		rs_state->Release();
	rs_state = nullptr;

	if (src_state) {
		src_state->GetDesc(&src_desc);
	} else {
		// There is no state set, so DX will be using defaults.
		// Set the source description to the defaults so the merge will still work as expected:
		src_desc.FillMode = D3D11_FILL_SOLID;
		src_desc.CullMode = D3D11_CULL_BACK;
		src_desc.FrontCounterClockwise = FALSE;
		src_desc.DepthBias = 0;
		src_desc.SlopeScaledDepthBias = 0.0f;
		src_desc.DepthBiasClamp = 0.0f;
		src_desc.DepthClipEnable = TRUE;
		src_desc.ScissorEnable = FALSE;
		src_desc.MultisampleEnable = FALSE;
		src_desc.AntialiasedLineEnable = FALSE;
	}

	memcpy_masked_merge(&rs_desc, &src_desc, &rs_mask, sizeof(D3D11_RASTERIZER_DESC));

	check_state_created(mOrigDevice1->CreateRasterizerState(&rs_desc, &rs_state), L"rasterizer");
}
