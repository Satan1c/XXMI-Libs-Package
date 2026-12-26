// Include before util.h or any header that includes it,
// to get the pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/globals.h"
#include "Platform/Windows/Os/cursor.h"
#include "Platform/Windows/Os/System.h"
#include <atomic>
#include <cassert>
#include <mutex>
#include <optional>
#include "Core/Values.h"
#include "Graphics/DirectX11/Commands/SoundCommands.h"
#include "Script/Commands/TargetParse.h"
#include <algorithm>
#include <string_view>

static void UpdateWindowInfo(CommandListState *state)
{
	if (state->window_rect.right)
		return;

	if (G->runtime_win32.hWnd)
		GetClientRect(G->runtime_win32.hWnd, &state->window_rect);
	else
		LogDebug("UpdateWindowInfo: No hWnd\n");
}

void UpdateCursorInfo(CommandListState *state)
{
	if (state->cursor_info.cbSize)
		return;

	state->cursor_info.cbSize = sizeof(CURSORINFO);
	GetCursorInfo(&state->cursor_info);
	memcpy(&state->cursor_window_coords, &state->cursor_info.ptScreenPos, sizeof(POINT));

	if (G->runtime_win32.hWnd)
		ScreenToClient(G->runtime_win32.hWnd, &state->cursor_window_coords);
	else
		LogDebug("UpdateCursorInfo: No hWnd\n");
}

void UpdateCursorInfoEx(CommandListState *state)
{
	if (state->cursor_info_ex.hbmMask)
		return;

	UpdateCursorInfo(state);

	GetIconInfo(state->cursor_info.hCursor, &state->cursor_info_ex);
}

// Uses an undocumented Windows API to get info about animated cursors and calculate the current frame based on the global tick count https://stackoverflow.com/questions/6969801/how-do-i-determine-if-the-current-mouse-cursor-is-animated
static unsigned GetCursorFrame(HCURSOR cursor)
{
	typedef HCURSOR(WINAPI* GET_CURSOR_FRAME_INFO)(HCURSOR, LPCWSTR, DWORD, DWORD*, DWORD*);
	static GET_CURSOR_FRAME_INFO fnGetCursorFrameInfo = nullptr;
	HMODULE libUser32 = nullptr;
	DWORD period = 6, frames = 1;

	if (!fnGetCursorFrameInfo) {
		libUser32 = LoadLibraryA("user32.dll");
		if (!libUser32)
			return 0;

		fnGetCursorFrameInfo = reinterpret_cast<GET_CURSOR_FRAME_INFO>(GetProcAddress(libUser32, "GetCursorFrameInfo"));
		if (!fnGetCursorFrameInfo)
			return 0;
	}

	fnGetCursorFrameInfo(cursor, L"", 0, &period, &frames);

	// Avoid divide by zero if not an animated cursor:
	if (!period || !frames)
		return 0;

	// period is a multiple of 1/60 seconds.
	// We should really use the ms since this cursor was most recently displayed,
	// but the global tick count works well enough and means we have less state to track:
	return (GetTickCount() * 6) / (period * 100) % frames;
}

static void _CreateTextureFromBitmap(HDC dc, const BITMAP *bitmap_obj,
		HBITMAP hbitmap, const CommandListState *state,
		ID3D11Texture2D **tex, ID3D11ShaderResourceView **view)
{
	D3D11_SHADER_RESOURCE_VIEW_DESC rv_desc;
	BITMAPINFOHEADER bmp_info;
	D3D11_SUBRESOURCE_DATA data;
	D3D11_TEXTURE2D_DESC desc;
	HRESULT hr;

	bmp_info.biSize = sizeof(BITMAPINFOHEADER);
	bmp_info.biWidth = bitmap_obj->bmWidth;
	bmp_info.biHeight = bitmap_obj->bmHeight;
	// Requesting 32bpp here to simplify the conversion process - the R1_UNORM format can't be used for the 1bpp mask because that format has a special purpose,
	// and requesting 8 or 16bpp would require an array of RGBQUADs after the BITMAPINFO structure for the pallette that I don't want to deal with,
	// and there is no DXGI_FORMAT for 24bpp... 32bpp should work for both the mask and palette:
	bmp_info.biBitCount = 32;
	bmp_info.biPlanes = 1;
	bmp_info.biCompression = BI_RGB;
	// Pretty sure these are ignored / output only in GetDIBits:
	bmp_info.biSizeImage = 0;
	bmp_info.biXPelsPerMeter = 0;
	bmp_info.biYPelsPerMeter = 0;
	bmp_info.biClrUsed = 0;
	bmp_info.biClrImportant = 0;

	// This padding came from an example on MSDN,
	// but I can't find the documentation that indicates exactly what it is supposed to be.
	// Since we're using 32bpp, this shouldn't matter anyway:
	data.SysMemPitch = ((bitmap_obj->bmWidth * bmp_info.biBitCount + 31) / 32) * 4;

	data.pSysMem = new char[data.SysMemPitch * bitmap_obj->bmHeight];

	if (!GetDIBits(dc, hbitmap, 0, bmp_info.biHeight,
			const_cast<LPVOID>(data.pSysMem), reinterpret_cast<BITMAPINFO*>(&bmp_info), DIB_RGB_COLORS)) {
		LogInfo("Software Mouse: GetDIBits() failed\n");
		goto err_free;
	}

	desc.Width = bitmap_obj->bmWidth;
	desc.Height = bitmap_obj->bmHeight;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	// FIXME: Use DXGI_FORMAT_B8G8R8X8_UNORM_SRGB if no alpha channel (there is no API to check)
	desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
	desc.SampleDesc.Count = 1;
	desc.SampleDesc.Quality = 0;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.CPUAccessFlags = 0;
	desc.MiscFlags = 0;

	LockResourceCreationMode();
	hr = state->mOrigDevice1->CreateTexture2D(&desc, &data, tex);
	UnlockResourceCreationMode();
	if (FAILED(hr)) {
		LogInfo("Software Mouse: CreateTexture2D Failed: %S\n", DescribeHresult(hr).c_str());
		goto err_free;
	}

	rv_desc.Format = desc.Format;
	rv_desc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	rv_desc.Texture2D.MostDetailedMip = 0;
	rv_desc.Texture2D.MipLevels = 1;

	hr = state->mOrigDevice1->CreateShaderResourceView(*tex, &rv_desc, view);
	if (FAILED(hr)) {
		LogInfo("Software Mouse: CreateShaderResourceView Failed: %S\n", DescribeHresult(hr).c_str());
		goto err_release_tex;
	}

	delete [] data.pSysMem;

	return;
err_release_tex:
	(*tex)->Release();
	*tex = nullptr;
err_free:
	delete [] data.pSysMem;
}

static void CreateTextureFromBitmap(HDC dc, HBITMAP hbitmap, CommandListState *state,
		ID3D11Texture2D **tex, ID3D11ShaderResourceView **view)
{
	BITMAP bitmap_obj;

	if (!GetObject(hbitmap, sizeof(BITMAP), &bitmap_obj)) {
		LogInfo("Software Mouse: GetObject() failed\n");
		return;
	}

	_CreateTextureFromBitmap(dc, &bitmap_obj, hbitmap, state, tex, view);
}

static void CreateTextureFromAnimatedCursor(
		HDC dc,
		HCURSOR cursor,
		UINT flags,
		HBITMAP static_bitmap,
		CommandListState *state,
		ID3D11Texture2D **tex,
		ID3D11ShaderResourceView **view
		)
{
	BITMAP bitmap_obj;
	HDC dc_mem;
	HBITMAP ani_bitmap;
	unsigned frame;

	if (!GetObject(static_bitmap, sizeof(BITMAP), &bitmap_obj)) {
		LogInfo("Software Mouse: GetObject() failed\n");
		return;
	}

	dc_mem = CreateCompatibleDC(dc);
	if (!dc_mem) {
		LogInfo("Software Mouse: CreateCompatibleDC() failed\n");
		return;
	}

	ani_bitmap = CreateCompatibleBitmap(dc, bitmap_obj.bmWidth, bitmap_obj.bmHeight);
	if (!ani_bitmap) {
		LogInfo("Software Mouse: CreateCompatibleBitmap() failed\n");
		goto out_delete_mem_dc;
	}

	frame = GetCursorFrame(cursor);

	// To get a frame from an animated cursor we have to use DrawIconEx to draw it to another bitmap,
	// then we can create a texture from that bitmap:
	SelectObject(dc_mem, ani_bitmap);
	if (!DrawIconEx(dc_mem, 0, 0, cursor, bitmap_obj.bmWidth, bitmap_obj.bmHeight, frame, nullptr, flags)) {
		LogInfo("Software Mouse: DrawIconEx failed\n");
		// Fall back to getting the first frame from the static_bitmap we already have:
		_CreateTextureFromBitmap(dc, &bitmap_obj, static_bitmap, state, tex, view);
		goto out_delete_ani_bitmap;
	}

	_CreateTextureFromBitmap(dc, &bitmap_obj, ani_bitmap, state, tex, view);

out_delete_ani_bitmap:
	DeleteObject(ani_bitmap);
out_delete_mem_dc:
	DeleteDC(dc_mem);
}

void UpdateCursorResources(CommandListState *state)
{
	HDC dc;
	Profiling::State profiling_state;

	if (state->cursor_mask_tex || state->cursor_color_tex)
		return;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	UpdateCursorInfoEx(state);

	// Open question: should maybe be the device context for the window?
	dc = GetDC(nullptr);
	if (!dc) {
		LogInfo("Software Mouse: GetDC() failed\n");
		return;
	}

	if (state->cursor_info_ex.hbmColor) {
		// Colour cursor, which may or may not be animated,
		// but the animated routine will work either way:
		CreateTextureFromAnimatedCursor(
				dc,
				state->cursor_info.hCursor,
				DI_IMAGE,
				state->cursor_info_ex.hbmColor,
				state,
				&state->cursor_color_tex,
				&state->cursor_color_view);

		if (state->cursor_info_ex.hbmMask) {
			// Since it's a colour cursor the mask bitmap will be the regular height,
			// which will work with the animated routine:
			CreateTextureFromAnimatedCursor(
					dc,
					state->cursor_info.hCursor,
					DI_MASK,
					state->cursor_info_ex.hbmMask,
					state,
					&state->cursor_mask_tex,
					&state->cursor_mask_view);
		}
	} else if (state->cursor_info_ex.hbmMask) {
		// Black and white cursor,
		// which means the hbmMask bitmap is double height and won't work with the animated cursor routines,
		// so just turn the bitmap into a texture directly:
		CreateTextureFromBitmap(
				dc,
				state->cursor_info_ex.hbmMask,
				state,
				&state->cursor_mask_tex,
				&state->cursor_mask_view);
	}

	ReleaseDC(nullptr, dc);

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::cursor_overhead);
}

float HeuristicGetWindowWidth(CommandListState* state)
{
	float fret;
	// Try to get width from window_rect
	UpdateWindowInfo(state);
	fret = static_cast<float>(state->window_rect.right);
	if (fret >= 640) {
		return fret;
	}
	// Fallback to RES_WIDTH
	fret = static_cast<float>(G->runtime.mResolutionInfo.width);
	if (fret >= 640) {
		return fret;
	}
	// Fallback to RT_WIDTH
	ProcessParamRTSize(state);
	fret = state->rt_width;
	if (fret >= 640) {
		return fret;

	}
	// All methods failed, return fallback width
	return static_cast<float>(G->config.gFallbackScreenWidth);
}

float HeuristicGetWindowHeight(CommandListState* state)
{
	float fret;
	// Try to get height from window_rect
	UpdateWindowInfo(state);
	fret = static_cast<float>(state->window_rect.bottom);
	if (fret >= 480) {
		return fret;
	}
	// Fallback to RES_HEIGHT
	fret = static_cast<float>(G->runtime.mResolutionInfo.height);
	if (fret >= 480) {
		return fret;
	}
	// Fallback to RT_HEIGHT
	ProcessParamRTSize(state);
	fret = state->rt_height;
	if (fret >= 480) {
		return fret;
	}
	// All methods failed, return fallback height
	return static_cast<float>(G->config.gFallbackScreenHeight);
}

// Explicit rather than self-registering, so a missing call shows up as an error instead of an empty parse.
static xxmi::OperandRegistry expression_operands;
static std::once_flag expression_operands_once;

// Set only after the fill: a throw part-way through leaves the registry unobservable.
static std::atomic<bool> expression_operands_registered;

static void report_duplicate_keywords(const xxmi::OperandRegistry &registry)
{
	for (const std::wstring &name : registry.duplicate_keywords()) {
		LogOverlayW(LOG_DIRE, L"BUG: Operand keyword registered twice: %ls\n", name.c_str());
		assert(false);
	}
}

static void fill_expression_operands()
{
	xxmi::OperandRegistry filled;

	xxmi::RegisterCoreOperands(filled);
	RegisterD3D11Operands(filled);
	report_duplicate_keywords(filled);

	expression_operands = std::move(filled);
	expression_operands_registered.store(true, std::memory_order_release);
}

void RegisterExpressionOperands()
{
	std::call_once(expression_operands_once, fill_expression_operands);
}

const xxmi::OperandRegistry *GetExpressionOperands(const char *caller)
{
	if (!expression_operands_registered.load(std::memory_order_acquire)) {
		LogOverlay(LOG_DIRE, "ERROR: %s: expression operands not registered before parsing\n", caller);
		assert(expression_operands_registered.load(std::memory_order_acquire));
		return nullptr;
	}

	return &expression_operands;
}

using namespace xxmi;

static std::optional<UINT> render_target_mip_slice(ID3D11RenderTargetView *view)
{
	D3D11_RENDER_TARGET_VIEW_DESC desc;
	view->GetDesc(&desc);

	switch (desc.ViewDimension) {
	case D3D11_RTV_DIMENSION_TEXTURE1D:
		return desc.Texture1D.MipSlice;
	case D3D11_RTV_DIMENSION_TEXTURE1DARRAY:
		return desc.Texture1DArray.MipSlice;
	case D3D11_RTV_DIMENSION_TEXTURE2D:
		return desc.Texture2D.MipSlice;
	case D3D11_RTV_DIMENSION_TEXTURE2DARRAY:
		return desc.Texture2DArray.MipSlice;
	case D3D11_RTV_DIMENSION_TEXTURE2DMS:
	case D3D11_RTV_DIMENSION_TEXTURE2DMSARRAY:
		return 0;
	case D3D11_RTV_DIMENSION_TEXTURE3D:
		return desc.Texture3D.MipSlice;
	default:
		return std::nullopt;
	}
}

struct TextureSize {
	UINT width;
	UINT height;
};

template <typename Texture, typename Desc>
static Desc texture_desc(ID3D11Resource *resource)
{
	Desc desc;
	static_cast<Texture *>(resource)->GetDesc(&desc);

	return desc;
}

static std::optional<TextureSize> top_mip_size(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);

	switch (dimension) {
	case D3D11_RESOURCE_DIMENSION_TEXTURE1D: {
		const auto desc = texture_desc<ID3D11Texture1D, D3D11_TEXTURE1D_DESC>(resource);
		return TextureSize{desc.Width, 1};
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE2D: {
		const auto desc = texture_desc<ID3D11Texture2D, D3D11_TEXTURE2D_DESC>(resource);
		return TextureSize{desc.Width, desc.Height};
	}
	case D3D11_RESOURCE_DIMENSION_TEXTURE3D: {
		const auto desc = texture_desc<ID3D11Texture3D, D3D11_TEXTURE3D_DESC>(resource);
		return TextureSize{desc.Width, desc.Height};
	}
	default:
		return std::nullopt;
	}
}

static float mip_extent(const UINT size, const UINT mip_slice)
{
	return static_cast<float>(std::max(1u, size >> mip_slice));
}

static void set_rt_size(CommandListState *state, ID3D11RenderTargetView *view)
{
	const std::optional<UINT> mip_slice = render_target_mip_slice(view);
	if (!mip_slice)
		return;

	ID3D11Resource *res = nullptr;
	view->GetResource(&res);
	if (!res)
		return;

	if (const std::optional<TextureSize> size = top_mip_size(res)) {
		state->rt_width = mip_extent(size->width, *mip_slice);
		state->rt_height = mip_extent(size->height, *mip_slice);
	}

	res->Release();
}

void ProcessParamRTSize(CommandListState *state)
{
	ID3D11RenderTargetView *view = nullptr;

	if (state->rt_width != -1)
		return;

	state->mContext->mTracker.RenderTargets(1, &view);
	if (!view)
		return;

	view->AddRef();

	set_rt_size(state, view);

	view->Release();
}

void UpdateScissorInfo(CommandListState *state)
{
	const UINT num = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;

	if (state->scissor_valid)
		return;

	state->mContext->mTracker.ScissorRects(num, state->scissor_rects);

	state->scissor_valid = true;
}

float ProcessTextureFilter(CommandListState *state, ResourceCopyTarget &texture_filter_target)
{
	switch (texture_filter_target.spec.evaluation_mode)
	{
		case ResourceCopyTargetEvaluationMode::RESOURCE:
			// A pool match as a condition only asks whether an entry matches: the entry's file is not loaded.
			if (texture_filter_target.spec.pool_match)
				return texture_filter_target.MatchPoolEntry(state) ? 1.0f : 0.0f;

			return texture_filter_target.TextureFilterIndex(state);

		case ResourceCopyTargetEvaluationMode::VARIABLE:
			return texture_filter_target.ReadPoolVariable(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_IDENTITY:
			return texture_filter_target.GetResourceId(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_STRIDE:
			return texture_filter_target.GetResourceStride(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_FORMAT:
			return texture_filter_target.GetResourceFormat(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_WIDTH:
			return texture_filter_target.GetResourceWidth(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_HEIGHT:
			return texture_filter_target.GetResourceHeight(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_ARRAY:
			return texture_filter_target.GetResourceArray(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_MIPS:
			return texture_filter_target.GetResourceMips(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_HAMMING_DISTANCE:
			return texture_filter_target.GetResourceHammingDistance(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_MATCH:
			return texture_filter_target.GetResourceMatch(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_BIND_FLAGS:
			return static_cast<float>(texture_filter_target.GetResourceBindFlags(state));

		case ResourceCopyTargetEvaluationMode::RESOURCE_SIZE:
			return texture_filter_target.GetResourceSize(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_OFFSET:
			return texture_filter_target.GetResourceOffset(state);
			
		case ResourceCopyTargetEvaluationMode::RESOURCE_REGION_HASH:
			return texture_filter_target.GetResourceRegionHash(state);

		case ResourceCopyTargetEvaluationMode::RESOURCE_SPATIAL_HASH:
			return texture_filter_target.GetResourceSpatialHash(state);
			
		case ResourceCopyTargetEvaluationMode::RESOURCE_SOURCE_STRIDE:
		{
			const CustomResource* custom_resource = texture_filter_target.GetCustomResource(state);
			if (custom_resource != nullptr)
				return static_cast<float>(custom_resource->source_stride);
			else
				// Return -1 for ResourceCopyTarget with non-custom resource
				return -1.0f;
		}

		case ResourceCopyTargetEvaluationMode::POOL_INDEX:
		{
			const CustomResource* custom_resource = texture_filter_target.GetCustomResource(state);
			if (custom_resource != nullptr)
				// Return X for ResourceCopyTarget with custom resource from pool
				//
				//   * X in range [0, texture_filter_target.custom_resource_pool->resources.size() - 1]
				//
				// Return -1 for ResourceCopyTarget with pool template resource
				//
				// Return -2 for ResourceCopyTarget with regular custom resource
				return static_cast<float>(custom_resource->pool_index);
			else
				// Return -3 for ResourceCopyTarget with non-custom resource
				return -3.0f;
		}

		case ResourceCopyTargetEvaluationMode::POOL_LAST_FRAME:
			return texture_filter_target.GetPoolElementLastFrame(state);

		case ResourceCopyTargetEvaluationMode::POOL_IDENTITY:
			return texture_filter_target.GetPoolId();

		case ResourceCopyTargetEvaluationMode::POOL_SIZE:
			if (texture_filter_target.custom_resource_pool != nullptr)
				return static_cast<float>(texture_filter_target.custom_resource_pool->GetPoolSize());
			else
				return -1.0f;

		default:
			return 0.0f;
	}
}

namespace {

// The slot is an expression, so it is only known at run time;
// an out of range value reads as "not declared" and warns once rather than every draw.
bool read_slot_id(CommandListState *state, ShaderTarget &shader_target, const size_t slot_count, size_t *slot_id)
{
	static bool warned = false;

	if (slot_from_float(shader_target.member_args[0].GetValue(state), slot_count, slot_id))
		return true;

	if (!warned) {
		warned = true;
		LogOverlay(LOG_WARNING, "WARNING: Shader slot out of range (valid slots are 0-%zu), reading as not declared\n",
				slot_count - 1);
	}

	return false;
}

}

float ProcessShaderFilter(CommandListState *state, ShaderTarget &shader_target)
{
	const xxmi::d3d11::D3D11Context *mContext = state->mContext;
	ID3D11DeviceChild *shader = nullptr;

	switch (shader_target.shader_type)
	{
		case L'v':
			shader = mContext->mCurrentVertexShaderHandle;
			break;
		case L'h':
			shader = mContext->mCurrentHullShaderHandle;
			break;
		case L'd':
			shader = mContext->mCurrentDomainShaderHandle;
			break;
		case L'g':
			shader = mContext->mCurrentGeometryShaderHandle;
			break;
		case L'p':
			shader = mContext->mCurrentPixelShaderHandle;
			break;
		case L'c':
			shader = mContext->mCurrentComputeShaderHandle;
			break;
		default:
			LogOverlay(LOG_DIRE, "BUG: Unknown shader filter type: \"%C\"\n", shader_target.shader_type);
			break;
	}

	if (!shader)
		return -0.0;  // Negative zero means no shader bound.

	const std::optional<UINT64> shader_hash = find_shader_hash(shader);

	if (!shader_hash)
		return 0.0;

	if (shader_target.evaluation_mode == ShaderTargetEvaluationMode::SHADER)
	{
		const ShaderOverrideMap::iterator override = lookup_shaderoverride(*shader_hash);
		if (override == G->shaders_d3d11.mShaderOverrideMap.end())
			return 0.0;  // Positive zero means shader bound with no ShaderOverride.

		if (override->second.filter_index != FLT_MAX)
			return override->second.filter_index;

		return 1.0;  // Matched ShaderOverride / ShaderRegex, but no filter_index.
	}

	//LogDebug("ShaderTarget Member Evaluation hash=%016I64x\n", shader_it->second);

	const ShaderBindings *bindings = find_shader_bindings(*shader_hash);
	if (!bindings) {
		return 0.0;  // No cached bindings: nothing to match;
	}

	switch (shader_target.evaluation_mode)
	{
	case ShaderTargetEvaluationMode::DCL_CB_TYPE:
	{
		size_t slot_id;
		if (!read_slot_id(state, shader_target, bindings->constant_buffers.size(), &slot_id))
			return -1.0;

		return static_cast<float>(bindings->constant_buffers[slot_id].type);
	}
	case ShaderTargetEvaluationMode::DCL_CB_SIZE:
	{
		size_t slot_id;
		if (!read_slot_id(state, shader_target, bindings->constant_buffers.size(), &slot_id))
			return -1.0;

		const ShaderConstantBuffer& cb = bindings->constant_buffers[slot_id];

		if (cb.type == ShaderConstantBufferType::NONE)
			return -1.0;  // Negative one means CB is not declared for this slot.

		return static_cast<float>(cb.size);
	}
	case ShaderTargetEvaluationMode::DCL_SRV_TYPE:
	{
		size_t slot_id;
		if (!read_slot_id(state, shader_target, bindings->resources.size(), &slot_id))
			return -1.0;

		return static_cast<float>(bindings->resources[slot_id].type);
	}
	case ShaderTargetEvaluationMode::DCL_SRV_STRIDE:
	{
		size_t slot_id;
		if (!read_slot_id(state, shader_target, bindings->resources.size(), &slot_id))
			return -1.0;

		const ShaderResource& t = bindings->resources[slot_id];

		if (t.type == ShaderResourceType::NONE)
			return -1.0;  // Negative one means SRV is not declared for this slot.

		return static_cast<float>(t.stride);
	}
	case ShaderTargetEvaluationMode::DCL_SRV_DIMENSION:
	{
		size_t slot_id;
		if (!read_slot_id(state, shader_target, bindings->resources.size(), &slot_id))
			return -1.0;

		const ShaderResource& t = bindings->resources[slot_id];

		if (t.type == ShaderResourceType::NONE)
			return -1.0;  // Negative one means SRV is not declared for this slot.

		return static_cast<float>(t.dimension);
	}
	case ShaderTargetEvaluationMode::DCL_CB_SLOT_COUNT:
	{
		return static_cast<float>(bindings->constant_buffer_slots.count);
	}
	case ShaderTargetEvaluationMode::DCL_CB_FIRST_SLOT:
	{
		const auto& range = bindings->constant_buffer_slots;
		return range.count ? static_cast<float>(range.first) : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_CB_LAST_SLOT:
	{
		const auto& range = bindings->constant_buffer_slots;
		return range.count ? static_cast<float>(range.last) : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_SLOT_COUNT:
	{
		return static_cast<float>(bindings->resource_slots.count);
	}
	case ShaderTargetEvaluationMode::DCL_SRV_FIRST_SLOT:
	{
		const auto& range = bindings->resource_slots;
		return range.count ? static_cast<float>(range.first) : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_LAST_SLOT:
	{
		const auto& range = bindings->resource_slots;
		return range.count ? static_cast<float>(range.last) : -1.0f;
	}
	}
	
	return 0.0;
}

float ProcessResourceFilter(CommandListState* state, ResourceFilterTarget &filter_target)
{
	const ResourceFilter* resource_filter = filter_target.GetFilter();

	if (!resource_filter)
		return 0.0f;

	switch (filter_target.evaluation_mode)
	{
	case ResourceFilterTargetEvaluationMode::FILTER_IDENTITY:
		return filter_target.GetFilterId(state);

	case ResourceFilterTargetEvaluationMode::FORMAT:
		return static_cast<float>(static_cast<DXGI_FORMAT>(resource_filter->match_format));

	case ResourceFilterTargetEvaluationMode::CONFIDENCE:
		return resource_filter->match_confidence;
	}

	return 0.0f;
}


namespace {

// Every switch over a kind enum covers it: reaching this is a bug, so no default hides new enumerators.
void unknown_kind(const char *what)
{
	LogOverlay(LOG_DIRE, "BUG: Unknown %s kind\n", what);
	assert(false);
}

float read_call_info(const CommandListState &state, uint32_t DrawMetadata::*member)
{
	if (!state.call_info)
		return 0;

	return static_cast<float>(state.call_info->*member);
}

enum class CursorAxis { X, Y };

// The cursor as a fraction of the window: UpdateCursorInfo leaves the screen position in cursor_window_coords without a window.
float read_cursor_fraction(CommandListState &state, const CursorAxis axis)
{
	UpdateCursorInfo(&state);

	const bool is_x = axis == CursorAxis::X;
	const float window_size = is_x ? HeuristicGetWindowWidth(&state) : HeuristicGetWindowHeight(&state);
	const LONG window_position = is_x ? state.cursor_window_coords.x : state.cursor_window_coords.y;

	if (window_size <= 0)
		return 0;

	return static_cast<float>(window_position) / window_size;
}

class ScissorOperand final : public D3D11StateOperand<ScissorOperand> {
public:
	ScissorOperand(const ScissorSide side, const unsigned index) : side(side), index(index) {}

	float read(CommandListState &state)
	{
		UpdateScissorInfo(&state);
		const RECT &rect = state.scissor_rects[index];

		switch (side) {
		case ScissorSide::Left:
			return static_cast<float>(rect.left);
		case ScissorSide::Top:
			return static_cast<float>(rect.top);
		case ScissorSide::Right:
			return static_cast<float>(rect.right);
		case ScissorSide::Bottom:
			return static_cast<float>(rect.bottom);
		}

		unknown_kind("scissor side");
		return 0;
	}

private:
	ScissorSide side;
	unsigned index;
};

enum class StateKind : uint32_t {
	VertexCount,
	IndexCount,
	InstanceCount,
	FirstVertex,
	FirstIndex,
	FirstInstance,
	ThreadGroupCountX,
	ThreadGroupCountY,
	ThreadGroupCountZ,
	IndirectOffset,
	DrawType,
	DrawNumber,
	DispatchNumber,
	RtWidth,
	RtHeight,
	WindowWidth,
	WindowHeight,
	CursorVisible,
	CursorScreenX,
	CursorScreenY,
	CursorWindowX,
	CursorWindowY,
	CursorX,
	CursorY,
	CursorHotspotX,
	CursorHotspotY,
};

// Every operand that is a plain read of the command list state.
class StateReadOperand final : public D3D11StateOperand<StateReadOperand> {
public:
	explicit StateReadOperand(const StateKind kind) : kind(kind) {}

	float read(CommandListState &state)
	{
		switch (kind) {
		case StateKind::VertexCount:
			return read_call_info(state, &DrawMetadata::VertexCount);
		case StateKind::IndexCount:
			return read_call_info(state, &DrawMetadata::IndexCount);
		case StateKind::InstanceCount:
			return read_call_info(state, &DrawMetadata::InstanceCount);
		case StateKind::FirstVertex:
			return read_call_info(state, &DrawMetadata::FirstVertex);
		case StateKind::FirstIndex:
			return read_call_info(state, &DrawMetadata::FirstIndex);
		case StateKind::FirstInstance:
			return read_call_info(state, &DrawMetadata::FirstInstance);
		case StateKind::ThreadGroupCountX:
			return read_call_info(state, &DrawMetadata::ThreadGroupCountX);
		case StateKind::ThreadGroupCountY:
			return read_call_info(state, &DrawMetadata::ThreadGroupCountY);
		case StateKind::ThreadGroupCountZ:
			return read_call_info(state, &DrawMetadata::ThreadGroupCountZ);
		case StateKind::IndirectOffset:
			return read_call_info(state, &DrawMetadata::args_offset);
		case StateKind::DrawType:
			return state.call_info ? static_cast<float>(state.call_info->type) : 0;
		case StateKind::DrawNumber:
			return static_cast<float>(state.mContext->GetDrawNumber());
		case StateKind::DispatchNumber:
			return static_cast<float>(state.mContext->GetDispatchNumber());

		case StateKind::RtWidth:
			ProcessParamRTSize(&state);
			return state.rt_width;
		case StateKind::RtHeight:
			ProcessParamRTSize(&state);
			return state.rt_height;
		case StateKind::WindowWidth:
			return HeuristicGetWindowWidth(&state);
		case StateKind::WindowHeight:
			return HeuristicGetWindowHeight(&state);

		case StateKind::CursorVisible:
			UpdateCursorInfo(&state);
			return !!(state.cursor_info.flags & CURSOR_SHOWING);
		case StateKind::CursorScreenX:
			UpdateCursorInfo(&state);
			return static_cast<float>(state.cursor_info.ptScreenPos.x);
		case StateKind::CursorScreenY:
			UpdateCursorInfo(&state);
			return static_cast<float>(state.cursor_info.ptScreenPos.y);
		case StateKind::CursorWindowX:
			UpdateCursorInfo(&state);
			return static_cast<float>(state.cursor_window_coords.x);
		case StateKind::CursorWindowY:
			UpdateCursorInfo(&state);
			return static_cast<float>(state.cursor_window_coords.y);
		case StateKind::CursorX:
			return read_cursor_fraction(state, CursorAxis::X);
		case StateKind::CursorY:
			return read_cursor_fraction(state, CursorAxis::Y);
		case StateKind::CursorHotspotX:
			UpdateCursorInfoEx(&state);
			return static_cast<float>(state.cursor_info_ex.xHotspot);
		case StateKind::CursorHotspotY:
			UpdateCursorInfoEx(&state);
			return static_cast<float>(state.cursor_info_ex.yHotspot);
		}

		unknown_kind("state operand");
		return 0;
	}

private:
	StateKind kind;
};

class ShaderOperand final : public D3D11StateOperand<ShaderOperand> {
public:
	ShaderTarget target;

	float read(CommandListState &state) { return ProcessShaderFilter(&state, target); }
};

class ResourceFilterOperand final : public D3D11StateOperand<ResourceFilterOperand> {
public:
	ResourceFilterTarget target;

	float read(CommandListState &state) { return ProcessResourceFilter(&state, target); }
};

// Reads from the DX11 ini params, so it needs no command list state.
class IniParamOperand final : public OperandNode {
public:
	explicit IniParamOperand(const xxmi::core::IniParamRef &param) : param(param) {}

	float evaluate(ExecutionContext *) override
	{
		return reinterpret_cast<const float *>(G->config_d3d11.iniParams.data())[param.slot()];
	}

	bool allowed_outside_command_list() const override { return true; }

private:
	xxmi::core::IniParamRef param;
};

// Needs the window, not the command list state.
class EffectiveDpiOperand final : public OperandNode {
public:
	float evaluate(ExecutionContext *) override { return get_effective_dpi(); }

	bool allowed_outside_command_list() const override { return true; }
};

std::shared_ptr<OperandNode> resolve_slot(const std::wstring &token, const OperandLookupScope &context)
{
	auto node = std::make_shared<TextureOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope, false))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_target(const std::wstring &token, const OperandLookupScope &context)
{
	auto node = std::make_shared<TextureOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_shader(const std::wstring &token, const OperandLookupScope &context)
{
	auto node = std::make_shared<ShaderOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_resource_filter(const std::wstring &token, const OperandLookupScope &context)
{
	auto node = std::make_shared<ResourceFilterOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_ini_param(const std::wstring &token, const OperandLookupScope &)
{
	xxmi::core::IniParamRef param(0, xxmi::core::IniParamComponent::Type::X);

	if (!xxmi::core::ParseIniParamName(token.c_str(), &param))
		return nullptr;

	// Reserve space in IniParams for this variable:
	G->config.iniParamsReserved = std::max(G->config.iniParamsReserved, param.idx + 1);

	return std::make_shared<IniParamOperand>(param);
}

std::shared_ptr<OperandNode> make_constant(const float value)
{
	return std::make_shared<ConstantNode>(value);
}

// `scissor0_top`; the unindexed `scissor_top` is a plain keyword.
std::shared_ptr<OperandNode> resolve_scissor(const std::wstring &token, const OperandLookupScope &)
{
	ScissorToken scissor;

	if (!ParseScissorToken(token, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE, &scissor))
		return nullptr;

	return std::make_shared<ScissorOperand>(scissor.side, scissor.index);
}

std::shared_ptr<OperandNode> resolve_constant_keyword(const std::wstring &token, const OperandLookupScope &)
{
	float value;

	if (!ParseConstantKeyword(token, &value))
		return nullptr;

	return make_constant(value);
}

void register_resolvers(OperandRegistry &registry)
{
	registry.add_resolver(OperandStage::Slot, resolve_slot);
	registry.add_resolver(OperandStage::IniParam, resolve_ini_param);
	registry.add_resolver(OperandStage::Keyword, resolve_constant_keyword);
	registry.add_resolver(OperandStage::Scissor, resolve_scissor);
	registry.add_resolver(OperandStage::Target, resolve_target);
	registry.add_resolver(OperandStage::Filter, resolve_resource_filter);
	registry.add_resolver(OperandStage::Sound, ResolveSoundOperand);
	registry.add_resolver(OperandStage::Shader, resolve_shader);
}

constexpr KeywordRow<StateKind> state_keywords[] = {
	{L"vertex_count", StateKind::VertexCount},
	{L"index_count", StateKind::IndexCount},
	{L"instance_count", StateKind::InstanceCount},
	{L"first_vertex", StateKind::FirstVertex},
	{L"first_index", StateKind::FirstIndex},
	{L"first_instance", StateKind::FirstInstance},
	{L"thread_group_count_x", StateKind::ThreadGroupCountX},
	{L"thread_group_count_y", StateKind::ThreadGroupCountY},
	{L"thread_group_count_z", StateKind::ThreadGroupCountZ},
	{L"indirect_offset", StateKind::IndirectOffset},
	{L"draw_type", StateKind::DrawType},
	{L"draw_number", StateKind::DrawNumber},
	{L"dispatch_number", StateKind::DispatchNumber},
	{L"rt_width", StateKind::RtWidth},
	{L"rt_height", StateKind::RtHeight},
	{L"window_width", StateKind::WindowWidth},
	{L"window_height", StateKind::WindowHeight},
	{L"cursor_showing", StateKind::CursorVisible},
	{L"cursor_screen_x", StateKind::CursorScreenX},
	{L"cursor_screen_y", StateKind::CursorScreenY},
	{L"cursor_window_x", StateKind::CursorWindowX},
	{L"cursor_window_y", StateKind::CursorWindowY},
	{L"cursor_x", StateKind::CursorX},
	{L"cursor_y", StateKind::CursorY},
	{L"cursor_hotspot_x", StateKind::CursorHotspotX},
	{L"cursor_hotspot_y", StateKind::CursorHotspotY},
};

// Without an index these read scissor rectangle 0.
constexpr KeywordRow<ScissorSide> scissor_keywords[] = {
	{L"scissor_left", ScissorSide::Left},
	{L"scissor_top", ScissorSide::Top},
	{L"scissor_right", ScissorSide::Right},
	{L"scissor_bottom", ScissorSide::Bottom},
};

// The keywords that need neither the command list state nor a plain read of it.
enum class StandaloneKind : uint32_t { EffectiveDpi, ResourceFilter };

constexpr KeywordRow<StandaloneKind> standalone_keywords[] = {
	{L"effective_dpi", StandaloneKind::EffectiveDpi},
	{L"resource_filter", StandaloneKind::ResourceFilter},
};

std::shared_ptr<OperandNode> make_state_read(const uint32_t kind)
{
	return std::make_shared<StateReadOperand>(static_cast<StateKind>(kind));
}

std::shared_ptr<OperandNode> make_scissor_keyword(const uint32_t kind)
{
	return std::make_shared<ScissorOperand>(static_cast<ScissorSide>(kind), 0);
}

std::shared_ptr<OperandNode> make_standalone(const uint32_t kind)
{
	switch (static_cast<StandaloneKind>(kind)) {
	case StandaloneKind::EffectiveDpi:
		return std::make_shared<EffectiveDpiOperand>();
	case StandaloneKind::ResourceFilter:
		return std::make_shared<ResourceFilterOperand>();
	}

	unknown_kind("standalone operand");
	return nullptr;
}

}

void RegisterD3D11Operands(OperandRegistry &registry)
{
	register_resolvers(registry);

	registry.add_keywords(state_keywords, make_state_read);
	registry.add_keywords(scissor_keywords, make_scissor_keyword);
	registry.add_keywords(standalone_keywords, make_standalone);
}
