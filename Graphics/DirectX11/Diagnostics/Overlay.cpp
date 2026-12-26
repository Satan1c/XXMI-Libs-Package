// This Overlay class is to encapsulate all the on-screen drawing code,
// including creating and using the DirectXTK code.

#include "Graphics/DirectX11/Diagnostics/Overlay.h"

#include <DirectXColors.h>
//#include <StrSafe.h>

#include "SimpleMath.h"
#include "SpriteBatch.h"

#include "Core/Logging/log.h"
#include "Common/version.h"
#include "Core/Text.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"

#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"

#include <stdexcept>

#define MAX_SIMULTANEOUS_NOTICES 10

static bool has_notice = false;
static unsigned notice_cleared_frame = 0;

static class Notices
{
public:
	std::vector<OverlayNotice> notices[NUM_LOG_LEVELS];
	CRITICAL_SECTION lock;

	Notices()
	{
		InitializeCriticalSectionPretty(&lock);
	}

	~Notices()
	{
		DeleteCriticalSection(&lock);
	}
} notices;

struct LogLevelParams {
	DirectX::XMVECTORF32 colour;
	DWORD duration;
	bool hide_in_release;
	std::unique_ptr<DirectX::SpriteFont> Overlay::*font;
};

struct LogLevelParams log_levels[] = {
	{ DirectX::Colors::Red,       20000, false, &Overlay::mFontNotifications }, // DIRE
	{ DirectX::Colors::OrangeRed, 10000, false, &Overlay::mFontNotifications }, // WARNING
	{ DirectX::Colors::OrangeRed, 10000, false, &Overlay::mFontProfiling     }, // WARNING_MONOSPACE
	{ DirectX::Colors::Orange,     5000, false, &Overlay::mFontNotifications }, // NOTICE
	{ DirectX::Colors::LimeGreen,  2000, false, &Overlay::mFontNotifications }, // INFO
};

// Side note: Not really stoked with C++ string handling.  There are like 4 or
// 5 different ways to do things, all partly compatible, none a clear winner in
// terms of simplicity and clarity.  Generally speaking we'd want to use C++
// wstring and string, but there are no good output formatters.  Maybe the 
// newer iostream based pieces, but we'd still need to convert.
//
// The philosophy here and in other files, is to use whatever the API that we
// are using wants.  In this case it's a wchar_t* for DrawString, so we'll not
// do a lot of conversions and different formats, we'll just use wchar_t and its
// formatters.
//
// In particular, we also want to avoid 5 different libraries for string handling,
// Microsoft has way too many variants.  We'll use the regular C library from
// the standard c runtime, but use the _s safe versions.

// Max expected on-screen string size, used for buffer safe calls.
const int maxstring = 1024;


Overlay::Overlay(xxmi::d3d11::D3D11Device *pDevice, xxmi::d3d11::D3D11Context *pContext, IDXGISwapChain *pSwapChain)
{
	LogInfo("Overlay::Overlay created for %p\n", pSwapChain);
	LogInfo("  on D3D11Device: %p, D3D11Context: %p\n", pDevice, pContext);

	// Drawing environment for this swap chain. This is the game environment.
	// These should specifically avoid D3D11* objects,
	// to avoid object callbacks or other problems. We just want to draw here, nothing tricky.
	mDevice = pDevice;
	mContext = pContext;
	mOrigSwapChain = pSwapChain;

	// Must use trampoline context to prevent 3DMigoto hunting its own overlay:
	mOrigDevice = mDevice->GetPassThroughOrigDevice1();
	mOrigContext = pContext->GetPassThroughOrigContext1();

	// The courierbold.spritefont is now included as binary resource data attached
	// to the d3d11.dll.  We can fetch that resource and pass it to new SpriteFont
	// to avoid having to drag around the font file. We get the module
	// handle by address to ensure we don't get some other d3d11.dll, which
	// is of particular importance when we are injected into a Windows
	// Store app and may not even be called that ourselves.
	HMODULE handle = nullptr;
	GetModuleHandleEx(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS
			| GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
			reinterpret_cast<LPCWSTR>(LogOverlay), &handle);
	HRSRC rc = FindResource(handle, MAKEINTRESOURCE(IDR_COURIERBOLD), MAKEINTRESOURCE(SPRITEFONT));
	HGLOBAL rcData = LoadResource(handle, rc);
	DWORD fontSize = SizeofResource(handle, rc);
	uint8_t const* fontBlob = static_cast<const uint8_t*>(LockResource(rcData));

	// We want to use the original device and original context here, because
	// these will be used by DirectXTK to generate VertexShaders and PixelShaders
	// to draw the text, and we don't want to intercept those.
	mFont.reset(new DirectX::SpriteFont(mOrigDevice, fontBlob, fontSize));
	mFont->SetDefaultCharacter(L'?');

	// Courier is a nice choice for hunting status lines, and showing the
	// shader hashes since it is monospace, but for arbitrary notifications
	// we want something a little smaller, and variable width. Liberation
	// Sans has essentially the same metrics as Arial,
	// but is not encumbered.
	rc = FindResource(handle, MAKEINTRESOURCE(IDR_ARIAL), MAKEINTRESOURCE(SPRITEFONT));
	rcData = LoadResource(handle, rc);
	fontSize = SizeofResource(handle, rc);
	fontBlob = static_cast<const uint8_t*>(LockResource(rcData));
	mFontNotifications.reset(new DirectX::SpriteFont(mOrigDevice, fontBlob, fontSize));
	mFontNotifications->SetDefaultCharacter(L'?');

	// Smaller monospaced font for profiling text
	rc = FindResource(handle, MAKEINTRESOURCE(IDR_COURIERSMALL), MAKEINTRESOURCE(SPRITEFONT));
	rcData = LoadResource(handle, rc);
	fontSize = SizeofResource(handle, rc);
	fontBlob = static_cast<const uint8_t*>(LockResource(rcData));
	mFontProfiling.reset(new DirectX::SpriteFont(mOrigDevice, fontBlob, fontSize));
	mFontProfiling->SetDefaultCharacter(L'?');

	mSpriteBatch.reset(new DirectX::SpriteBatch(mOrigContext));

	// For dark background behind notification text, following
	// https://github.com/Microsoft/DirectXTK/wiki/Simple-rendering
	mStates.reset(new DirectX::CommonStates(mOrigDevice));
	mEffect.reset(new DirectX::BasicEffect(mOrigDevice));

	void const *shaderByteCode;
	size_t byteCodeLength;

	mEffect->SetVertexColorEnabled(true);
	mEffect->GetVertexShaderBytecode(&shaderByteCode, &byteCodeLength);

	const HRESULT hr = mOrigDevice->CreateInputLayout(DirectX::VertexPositionColor::InputElements,
			DirectX::VertexPositionColor::InputElementCount,
			shaderByteCode, byteCodeLength,
			mInputLayout.ReleaseAndGetAddressOf());
	if (FAILED(hr))
		throw std::runtime_error("CreateInputLayout failed");

	mPrimitiveBatch.reset(new DirectX::PrimitiveBatch<DirectX::VertexPositionColor>(mOrigContext));

	// We are actively using the Device and Context, so we need to make
	// sure they do not get Released without us.  This happened in FFXIV.
	//
	// We do not hold a reference on the swap chain, as that would prevent
	// the swap chain from being released until the overlay is deleted, but
	// the overlay will not be deleted until the swap chain is released,
	// and since the overlay also holds references to the device and
	// context this would prevent everything from being released. So long
	// as the overlay exists we know the swap chain hasn't been released
	// yet, so this is safe.
	//
	// Alternatively, we could forgo holding pointers to these at all,
	// since we can always get access to the device and immediate context
	// via SwapChain->GetParent(ID3D11Device) and GetImmediateContext(),
	// but that would mean extra calls in a fast path.
	//
	// Note that the swap chain itself also holds references to these two
	// now, so this is technically unecessary, but since the overlay code
	// still accesses these it is more safer to leave this in place (more
	// resistant to code changes in the swap chain breaking this).
	mDevice->AddRef();
	mContext->AddRef();
}

Overlay::~Overlay()
{
	LogInfo("Overlay::~Overlay deleted for SwapChain %p\n", mOrigSwapChain);
	// We Release the same interface we called AddRef on, and we use the
	// D3D11 interfaces to make sure that our cleanup code is run if this is the last reference.
	mContext->Release();
	mDevice->Release();
}


// -----------------------------------------------------------------------------

using namespace DirectX::SimpleMath;

// Expected to be called at DXGI::Present() to be the last thing drawn.

// Notes:
	//1) Active PS location(probably x / N format)
	//2) Active VS location(x / N format)
	//3) Error state of reload(syntax errors go red or something)
	//4) Duplicate Mark(maybe yellow text for location, red if Decompile failed)

	//Maybe:
	//5) Other state, like show_original active.
	//6) Active toggle override.


// We need to save off everything that DirectTK will clobber and
// restore it before returning to the application. This is necessary
// to prevent rendering issues in some games like The Long Dark, and
// helps avoid introducing pipeline errors in other games like The
// Witcher 3.
// Only saving and restoring the first RenderTarget, as the only one
// we change for drawing overlay.

void Overlay::SaveState()
{
	memset(&state, 0, sizeof(state));

	save_om_state(mOrigContext, &state.om_state);
	state.RSNumViewPorts = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	mOrigContext->RSGetViewports(&state.RSNumViewPorts, state.pViewPorts);

	mOrigContext->OMGetBlendState(&state.pBlendState, state.BlendFactor, &state.SampleMask);
	mOrigContext->OMGetDepthStencilState(&state.pDepthStencilState, &state.StencilRef);
	mOrigContext->RSGetState(&state.pRasterizerState);
	mOrigContext->PSGetSamplers(0, 1, state.samplers);
	mOrigContext->IAGetPrimitiveTopology(&state.topology);
	mOrigContext->IAGetInputLayout(&state.pInputLayout);
	// The counts are array sizes on input: with 0 the runtime reports how many instances are bound, but returns none.
	state.VSNumClassInstances = ARRAYSIZE(state.pVSClassInstances);
	mOrigContext->VSGetShader(&state.pVertexShader, state.pVSClassInstances, &state.VSNumClassInstances);
	state.PSNumClassInstances = ARRAYSIZE(state.pPSClassInstances);
	mOrigContext->PSGetShader(&state.pPixelShader, state.pPSClassInstances, &state.PSNumClassInstances);
	mOrigContext->IAGetVertexBuffers(0, 1, state.pVertexBuffers, state.Strides, state.Offsets);
	mOrigContext->IAGetIndexBuffer(&state.IndexBuffer, &state.Format, &state.Offset);
	mOrigContext->VSGetConstantBuffers(0, 1, state.pVSConstantBuffers);
	mOrigContext->PSGetConstantBuffers(0, 1, state.pPSConstantBuffers);
	mOrigContext->PSGetShaderResources(0, 1, state.pShaderResourceViews);
}

void Overlay::RestoreState()
{
	unsigned i;

	restore_om_state(mOrigContext, &state.om_state);

	mOrigContext->RSSetViewports(state.RSNumViewPorts, state.pViewPorts);

	mOrigContext->OMSetBlendState(state.pBlendState, state.BlendFactor, state.SampleMask);
	if (state.pBlendState)
		state.pBlendState->Release();

	mOrigContext->OMSetDepthStencilState(state.pDepthStencilState, state.StencilRef);
	if (state.pDepthStencilState)
		state.pDepthStencilState->Release();

	mOrigContext->RSSetState(state.pRasterizerState);
	if (state.pRasterizerState)
		state.pRasterizerState->Release();

	mOrigContext->PSSetSamplers(0, 1, state.samplers);
	if (state.samplers[0])
		state.samplers[0]->Release();

	mOrigContext->IASetPrimitiveTopology(state.topology);

	mOrigContext->IASetInputLayout(state.pInputLayout);
	if (state.pInputLayout)
		state.pInputLayout->Release();

	mOrigContext->VSSetShader(state.pVertexShader, state.pVSClassInstances, state.VSNumClassInstances);
	if (state.pVertexShader)
		state.pVertexShader->Release();
	for (i = 0; i < state.VSNumClassInstances; i++) {
		if (state.pVSClassInstances[i])
			state.pVSClassInstances[i]->Release();
	}

	mOrigContext->PSSetShader(state.pPixelShader, state.pPSClassInstances, state.PSNumClassInstances);
	if (state.pPixelShader)
		state.pPixelShader->Release();
	for (i = 0; i < state.PSNumClassInstances; i++) {
		if (state.pPSClassInstances[i])
			state.pPSClassInstances[i]->Release();
	}

	mOrigContext->IASetVertexBuffers(0, 1, state.pVertexBuffers, state.Strides, state.Offsets);
	if (state.pVertexBuffers[0])
		state.pVertexBuffers[0]->Release();

	mOrigContext->IASetIndexBuffer(state.IndexBuffer, state.Format, state.Offset);
	if (state.IndexBuffer)
		state.IndexBuffer->Release();

	mOrigContext->VSSetConstantBuffers(0, 1, state.pVSConstantBuffers);
	if (state.pVSConstantBuffers[0])
		state.pVSConstantBuffers[0]->Release();

	mOrigContext->PSSetConstantBuffers(0, 1, state.pPSConstantBuffers);
	if (state.pPSConstantBuffers[0])
		state.pPSConstantBuffers[0]->Release();

	mOrigContext->PSSetShaderResources(0, 1, state.pShaderResourceViews);
	if (state.pShaderResourceViews[0])
		state.pShaderResourceViews[0]->Release();

	// The overlay draws on the original context, so the mirror saw none of it:
	mContext->mTracker.MarkAllUnknown();
}

// We can't trust the game to have a proper drawing environment for DirectXTK.
//
// For two games we know of (Batman Arkham Knight and Project Cars) we were not
// getting an overlay, because apparently the rendertarget was left in an odd
// state.  This adds an init to be certain that the rendertarget is the backbuffer
// so that the overlay is drawn. 

HRESULT Overlay::InitDrawState()
{
	HRESULT hr;

	ID3D11Texture2D *pBackBuffer;
	hr = mOrigSwapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<LPVOID*>(&pBackBuffer));
	if (FAILED(hr))
		return hr;

	// By doing this every frame, we are always up to date with correct size,
	// and we need the address of the BackBuffer anyway, so this is low cost.
	D3D11_TEXTURE2D_DESC description;
	pBackBuffer->GetDesc(&description);
	mResolution = DirectX::XMUINT2(description.Width, description.Height);

	// use the back buffer address to create the render target
	ID3D11RenderTargetView *backbuffer;
	hr = mOrigDevice->CreateRenderTargetView(pBackBuffer, nullptr, &backbuffer);

	pBackBuffer->Release();

	if (FAILED(hr))
		return hr;

	// set the first render target as the back buffer, with no stencil
	mOrigContext->OMSetRenderTargets(1, &backbuffer, nullptr);

	// Holding onto a view of the back buffer can cause a crash on
	// ResizeBuffers, so it is very important we release it here - it will
	// still have a reference so long as it is bound to the pipeline -
	// i.e. until RestoreState() unbinds it. Holding onto this view caused
	// a crash in Mass Effect Andromeda when toggling full screen if the
	// hunting overlay had ever been displayed since launch.
	backbuffer->Release();

	// Make sure there is at least one open viewport for DirectXTK to use.
	D3D11_VIEWPORT openView = CD3D11_VIEWPORT(0.0, 0.0, static_cast<float>(mResolution.x), static_cast<float>(mResolution.y));
	mOrigContext->RSSetViewports(1, &openView);

	return S_OK;
}

void Overlay::DrawRectangle(float x, float y, float w, float h, float r, float g, float b, float opacity)
{
	const DirectX::XMVECTORF32 colour = {r, g, b, opacity};

	mOrigContext->OMSetBlendState(mStates->AlphaBlend(), nullptr, 0xFFFFFFFF);
	mOrigContext->OMSetDepthStencilState(mStates->DepthNone(), 0);
	mOrigContext->RSSetState(mStates->CullNone());

	// Use pixel coordinates to match SpriteBatch:
	const Matrix proj = Matrix::CreateScale(2.0f / mResolution.x, -2.0f / mResolution.y, 1)
		* Matrix::CreateTranslation(-1, 1, 0);
	mEffect->SetProjection(proj);

	// This call will change VS + PS + constant buffer state:
	mEffect->Apply(mOrigContext);

	mOrigContext->IASetInputLayout(mInputLayout.Get());

	mPrimitiveBatch->Begin();

	// DirectXTK is using 0,1,2 0,2,3, so layout the vectors clockwise:
	const DirectX::VertexPositionColor v1(Vector3(x  , y  , 0), colour);
	const DirectX::VertexPositionColor v2(Vector3(x+w, y  , 0), colour);
	const DirectX::VertexPositionColor v3(Vector3(x+w, y+h, 0), colour);
	const DirectX::VertexPositionColor v4(Vector3(x  , y+h, 0), colour);

	mPrimitiveBatch->DrawQuad(v1, v2, v3, v4);

	mPrimitiveBatch->End();
}

void Overlay::DrawOutlinedString(DirectX::SpriteFont *font, wchar_t const *text, DirectX::XMFLOAT2 const &position, DirectX::FXMVECTOR color)
{
	font->DrawString(mSpriteBatch.get(), text, position + Vector2(-1, 0), DirectX::Colors::Black);
	font->DrawString(mSpriteBatch.get(), text, position + Vector2( 1, 0), DirectX::Colors::Black);
	font->DrawString(mSpriteBatch.get(), text, position + Vector2( 0,-1), DirectX::Colors::Black);
	font->DrawString(mSpriteBatch.get(), text, position + Vector2( 0, 1), DirectX::Colors::Black);
	font->DrawString(mSpriteBatch.get(), text, position, color);
}

// -----------------------------------------------------------------------------

// The active shader will show where we are in each list. / 0 / 0 will mean that we are not 
// actively searching. 

static void AppendShaderText(wchar_t *fullLine, const wchar_t *type, int pos, size_t size)
{
	const bool vb = type && type[0] == L'V' && type[1] == L'B';
	if (size == 0 && (!vb))
		return;

	// The position is zero based, so we'll make it +1 for the humans.
	if (size != 0 && ++pos == 0)
		size = 0;
	else if (pos < 0)
		pos = 0;

	// Format: "VS:1/15"
	wchar_t append[maxstring];
	swprintf_s(append, maxstring, L"%ls:%d/%Iu ", type, pos, size);

	wcscat_s(fullLine, maxstring, append);
}


// We also want to show the count of active vertex, pixel, compute, geometry, domain, hull
// shaders, that are active in the frame.  Any that have a zero count will be stripped, to
// keep it from being too busy looking.

static void CreateShaderCountString(wchar_t *counts)
{
	wcscpy_s(counts, maxstring, L"");
	// The order here more or less follows how important these are for
	// shaderhacking. VS and PS are the absolute most important, CS is
	// pretty important, GS and DS show up from time to time and HS is not
	// important at all since we have never needed to fix one.
	AppendShaderText(counts, L"VS", G->hunting.mSelectedVertexShaderPos, G->hunting.mVisitedVertexShaders.size());
	AppendShaderText(counts, L"PS", G->hunting.mSelectedPixelShaderPos, G->hunting.mVisitedPixelShaders.size());
	AppendShaderText(counts, L"CS", G->hunting.mSelectedComputeShaderPos, G->hunting.mVisitedComputeShaders.size());
	AppendShaderText(counts, L"GS", G->hunting.mSelectedGeometryShaderPos, G->hunting.mVisitedGeometryShaders.size());
	AppendShaderText(counts, L"DS", G->hunting.mSelectedDomainShaderPos, G->hunting.mVisitedDomainShaders.size());
	AppendShaderText(counts, L"HS", G->hunting.mSelectedHullShaderPos, G->hunting.mVisitedHullShaders.size());

	if (G->hunting.mSelectedVertexBuffer != -1 || G->hunting.gSelectedVertexBufferSlotId != -1) {
		wchar_t osdString[maxstring];

		swprintf_s(osdString, maxstring, (G->hunting.gSelectedVertexBufferSlotId == -1) ? L"VB" : L"VB%u", G->hunting.gSelectedVertexBufferSlotId);
		AppendShaderText(counts, osdString, G->hunting.mSelectedVertexBufferPos, G->hunting.mVisitedVertexBuffers.size());
	}

	if (G->hunting.mSelectedIndexBuffer != -1)
		AppendShaderText(counts, L"IB", G->hunting.mSelectedIndexBufferPos, G->hunting.mVisitedIndexBuffers.size());

	if (G->hunting_d3d11.mSelectedRenderTarget != reinterpret_cast<ID3D11Resource *>(-1))
		AppendShaderText(counts, L"RT", G->hunting.mSelectedRenderTargetPos, G->hunting_d3d11.mVisitedRenderTargets.size());
}


// Need to convert from the current selection, mSelectedVertexShader as hash, and
// find the OriginalShaderInfo that matches.  This is a linear search instead of a
// hash lookup, because we don't have the ID3D11DeviceChild*.

static bool FindInfoText(wchar_t *info, UINT64 selectedShader)
{
	CriticalSectionGuard(&G->locks.mCriticalSection);

	for (const pair<ID3D11DeviceChild *, OriginalShaderInfo> loaded : G->shaders_d3d11.mReloadedShaders)
	{
		if ((loaded.second.hash == selectedShader) && !loaded.second.infoText.empty())
		{
			// We now use wcsncat_s instead of wcscat_s here,
			// because the later will terminate us if the resulting
			// string would overflow the destination buffer (or
			// fail with EINVAL if we change the parameter
			// validation so it doesn't terminate us). wcsncat_s
			// has a _TRUNCATE option that tells it to fill up as
			// much of the buffer as possible without overflowing
			// and will still NULL terminate the resulting string,
			// which will work fine for this case since that will
			// be more than we can fit on the screen anyway.
			// wcsncat would also work, but its count field is
			// silly (maxstring-strlen(info)-1) and VS complains.
			//
			// Skip past first two characters, which will always be //
			wcsncat_s(info, maxstring, loaded.second.infoText.c_str() + 2, _TRUNCATE);
			return true;
		}
	}
	return false;
}

std::wstring FormatSet(const std::set<uint32_t>& s, const std::wstring& sep, const uint32_t def)
{
	if (s.empty())
		return std::to_wstring(def);

	std::wstring result;
	bool first = true;

	for (const uint32_t v : s)
	{
		if (!first)
			result += sep;

		result += std::to_wstring(v);
		first = false;
	}

	return result;
}

// This is for a line of text as info about the currently selected shader.
// The line is pulled out of the header of the HLSL text file, and can be
// anything. Since there can be multiple shaders selected, VS and PS and HS for
// example, we'll show one line for each, but only those that are present
// in ShaderFixes and have something other than a blank line at the top.

void Overlay::DrawShaderInfoLine(const char *type, UINT64 selectedShader, float *y, bool shader)
{
	wchar_t osdString[maxstring];
	Vector2 strSize;
	Vector2 textPosition;
	float x = 0;

	if (shader) {
		if (selectedShader == -1)
			return;

		if (G->hunting.verbose_overlay)
			swprintf_s(osdString, maxstring, L"%S %016llx:", type, selectedShader);
		else
			swprintf_s(osdString, maxstring, L"%S:", type);

		if (!FindInfoText(osdString, selectedShader) && !G->hunting.verbose_overlay)
			return;
	} else {
		if (selectedShader == 0xffffffff || !G->hunting.verbose_overlay)
			return;

		DrawCallInfo* drawInfo;

		if (strcmp(type, "VB") == 0) {
			drawInfo = &G->hunting_d3d11.gSelectedVertexBufferDrawInfo;
			const uint32_t fallback_slot_id = G->hunting.gSelectedVertexBufferSlotId >= 0 ? G->hunting.gSelectedVertexBufferSlotId : 0;
			swprintf_s(osdString, maxstring, L"%S%s %08llx", type, FormatSet(G->hunting.gVisitedVertexBufferSlotIds, L"/", fallback_slot_id).c_str(), selectedShader);
		} else {
			drawInfo = &G->hunting_d3d11.gSelectedIndexBufferDrawInfo;
			swprintf_s(osdString, maxstring, L"%S %08llx", type, selectedShader);
		}

		const size_t len = wcslen(osdString);

		if (drawInfo->IndexCount)
			swprintf_s(osdString + len, maxstring - len, L" (IndexCount: %u, FirstIndex: %u)", drawInfo->IndexCount, drawInfo->FirstIndex);
		else if (drawInfo->VertexCount)
			swprintf_s(osdString + len, maxstring - len, L" (VertexCount: %u, FirstVertex: %u)", drawInfo->VertexCount, drawInfo->FirstVertex);
	}

	strSize = mFont->MeasureString(osdString);

	if (!G->hunting.verbose_overlay)
		x = std::max((mResolution.x - strSize.x) / 2.0f, 0.0f);

	textPosition = Vector2(x, *y);
	*y += strSize.y;
	DrawOutlinedString(mFont.get(), osdString, textPosition, DirectX::Colors::LimeGreen);
}

void Overlay::DrawShaderInfoLines(float *y)
{
	// Order is the same as the pipeline... Not quite the same as the count
	// summary line, which is sorted by "the order in which we added them"
	// (which to be fair, is pretty much their order of importance for our
	// purposes). Since these only show up while hunting, it is better to
	// have them reflect the actual order that they are run in. The summary
	// line can stay in order of importance since it is always shown.
	DrawShaderInfoLine("VB", G->hunting.mSelectedVertexBuffer, y, false);
	DrawShaderInfoLine("IB", G->hunting.mSelectedIndexBuffer, y, false);
	DrawShaderInfoLine("VS", G->hunting.mSelectedVertexShader, y, true);
	DrawShaderInfoLine("HS", G->hunting.mSelectedHullShader, y, true);
	DrawShaderInfoLine("DS", G->hunting.mSelectedDomainShader, y, true);
	DrawShaderInfoLine("GS", G->hunting.mSelectedGeometryShader, y, true);
	DrawShaderInfoLine("PS", G->hunting.mSelectedPixelShader, y, true);
	DrawShaderInfoLine("CS", G->hunting.mSelectedComputeShader, y, true);
	// FIXME? This one is stored as a handle, not a hash:
	if (G->hunting_d3d11.mSelectedRenderTarget != reinterpret_cast<ID3D11Resource *>(-1))
		DrawShaderInfoLine("RT", GetOrigResourceHash(G->hunting_d3d11.mSelectedRenderTarget), y, false);
}

void Overlay::DrawNotices(float *y)
{
	std::vector<OverlayNotice>::iterator notice;
	const DWORD time = GetTickCount();
	Vector2 textPosition;
	Vector2 strSize;
	int level, displayed = 0;

	EnterCriticalSectionPretty(&notices.lock);

	has_notice = false;
	for (level = 0; level < NUM_LOG_LEVELS; level++) {
		if (log_levels[level].hide_in_release && G->hunting.hunting == HUNTING_MODE_DISABLED)
			continue;

		for (notice = notices.notices[level].begin(); notice != notices.notices[level].end() && displayed < MAX_SIMULTANEOUS_NOTICES; ) {
			if (!notice->timestamp) {
				// Set the timestamp on the first present call
				// that we display the message after it was
				// issued. Means messages won't be missed if
				// they exceed the maximum we can display
				// simultaneously, and helps combat messages
				// disappearing too quickly if there have been
				// no present calls for a while after they were
				// issued.
				notice->timestamp = time;
			} else if ((time - notice->timestamp) > log_levels[level].duration) {
				notice = notices.notices[level].erase(notice);
				continue;
			}

			strSize = (this->*log_levels[level].font)->MeasureString(notice->message.c_str());

			DrawRectangle(0, *y, strSize.x + 3, strSize.y, 0, 0, 0, 0.75);

			(this->*log_levels[level].font)->DrawString(mSpriteBatch.get(), notice->message.c_str(), Vector2(0, *y), log_levels[level].colour);
			*y += strSize.y + 5;

			has_notice = true;
			notice++;
			displayed++;
		}
	}

	LeaveCriticalSection(&notices.lock);
}

void Overlay::UpdateProfilingLayout(const float y)
{
	if (mProfilingCacheValid &&
	    mProfilingRevision == Profiling::text_revision &&
	    mProfilingResolution.x == mResolution.x &&
	    mProfilingResolution.y == mResolution.y &&
	    mProfilingY == y)
		return;

	const float line_height = mFontProfiling->GetLineSpacing();
	const float available = static_cast<float>(mResolution.y) - y;
	const size_t max_lines = available > line_height ? static_cast<size_t>(available / line_height) : 1;

	mProfilingVisibleText = xxmi::ClipToLines(Profiling::text, max_lines);
	const Vector2 size = mFontProfiling->MeasureString(mProfilingVisibleText.c_str());
	mProfilingSize = DirectX::XMFLOAT2(size.x, size.y);

	mProfilingRevision = Profiling::text_revision;
	mProfilingResolution = mResolution;
	mProfilingY = y;
	mProfilingCacheValid = true;
}

void Overlay::DrawProfiling(float *y)
{
	Profiling::update_txt();

	UpdateProfilingLayout(*y);

	DrawRectangle(0, *y, mProfilingSize.x + 3, mProfilingSize.y, 0, 0, 0, 0.75);

	mFontProfiling->DrawString(mSpriteBatch.get(), mProfilingVisibleText.c_str(), Vector2(0, *y), DirectX::Colors::Goldenrod);
}

static void CreateInfoString(wchar_t* info)
{
	const wchar_t* marking_mode;
	marking_mode = lookup_enum_name(MarkingModeNames, G->hunting.marking_mode);

	swprintf_s(info, maxstring, L"Shader Hunting Mode (marking: %ls)", marking_mode);
}

void Overlay::DrawOverlay(void)
{
	Profiling::State profiling_state;
	HRESULT hr;

	if (G->hunting.hunting != HUNTING_MODE_ENABLED && !has_notice && Profiling::mode == Profiling::Mode::NONE)
		return;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	// Since some games did not like having us change their drawing state from
	// SpriteBatch, we now save and restore all state information for the GPU
	// around our drawing.  
	SaveState();
	{
		hr = InitDrawState();
		if (FAILED(hr))
			goto fail_restore;

		mSpriteBatch->Begin();
		{
			wchar_t osdString[maxstring];
			Vector2 strSize;
			Vector2 textPosition;
			float y = 10.0f;

			if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
				// Top of screen
				CreateShaderCountString(osdString);
				strSize = mFont->MeasureString(osdString);
				textPosition = Vector2((mResolution.x - strSize.x) / 2, y);
				DrawOutlinedString(mFont.get(), osdString, textPosition, DirectX::Colors::LimeGreen);
				y += strSize.y;

				DrawShaderInfoLines(&y);

				// Bottom of screen
				CreateInfoString(osdString);
				strSize = mFont->MeasureString(osdString);
				textPosition = Vector2((mResolution.x - strSize.x) / 2, (mResolution.y - strSize.y - 10));
				DrawOutlinedString(mFont.get(), osdString, textPosition, DirectX::Colors::LimeGreen);
			}

			if (has_notice)
				DrawNotices(&y);

			if (Profiling::mode != Profiling::Mode::NONE)
				DrawProfiling(&y);
		}
		mSpriteBatch->End();
	}
fail_restore:
	RestoreState();

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::overlay_overhead);
}

OverlayNotice::OverlayNotice(std::wstring message) :
	message(message),
	timestamp(0)
{
}

void ClearNotices()
{
	int level;

	if (notice_cleared_frame == G->timing.frame_no)
		return;

	EnterCriticalSectionPretty(&notices.lock);

	for (level = 0; level < NUM_LOG_LEVELS; level++)
		notices.notices[level].clear();

	notice_cleared_frame = G->timing.frame_no;
	has_notice = false;

	LeaveCriticalSection(&notices.lock);
}

// show_warnings = 0 hides the warnings only, errors stay visible.
static bool IsLevelShown(const LogLevel level)
{
	const bool is_warning = level == LOG_WARNING || level == LOG_WARNING_MONOSPACE;

	return !is_warning || G->config.gShowWarnings;
}

void LogOverlayW(LogLevel level, const wchar_t *fmt, ...)
{
	const bool show_overlay_message = IsLevelShown(level);

	if (!show_overlay_message && gLogVerbosity < LogVerbosity::WARNING)
		return;

	va_list ap, ap_overlay;

	va_start(ap, fmt);

	// The log call consumes ap, so the overlay formatting reads its own copy.
	va_copy(ap_overlay, ap);

	vLogWarningW(fmt, ap);

	if (!show_overlay_message) {
		va_end(ap_overlay);
		va_end(ap);
		return;
	}

	// Using _vsnwprintf_s so we don't crash if the message is too long for
	// the buffer, and truncate it instead - unless we can automatically
	// wrap the message, which DirectXTK doesn't appear to support, who
	// cares if it gets cut off somewhere off screen anyway?
	wchar_t msg[maxstring];
	_vsnwprintf_s(msg, maxstring, _TRUNCATE, fmt, ap_overlay);

	EnterCriticalSectionPretty(&notices.lock);

	notices.notices[level].emplace_back(msg);
	has_notice = true;

	LeaveCriticalSection(&notices.lock);

	va_end(ap_overlay);
	va_end(ap);
}

// ASCII version of the above. DirectXTK only understands wide strings, so we
// need to convert it to that, but we can't just convert the format and hand it
// to LogOverlayW, because that would reverse the meaning of %s and %S in the
// format string. Instead we do our own vLogInfo and _vsnprintf_s to handle the
// format string correctly and convert the result to a wide string.
void LogOverlay(LogLevel level, const char *fmt, ...)
{
	const bool show_overlay_message = IsLevelShown(level);

	if (!show_overlay_message && gLogVerbosity < LogVerbosity::WARNING)
		return;

	va_list ap, ap_overlay;

	va_start(ap, fmt);

	// The log call consumes ap, so the overlay formatting reads its own copy.
	va_copy(ap_overlay, ap);

	vLogWarning(fmt, ap);

	if (!show_overlay_message) {
		va_end(ap_overlay);
		va_end(ap);
		return;
	}

	if (!log_levels[level].hide_in_release || G->hunting.hunting) {
		char amsg[maxstring];
		wchar_t wmsg[maxstring];

		// Using _vsnprintf_s so we don't crash if the message is too long for
		// the buffer, and truncate it instead - unless we can automatically
		// wrap the message, which DirectXTK doesn't appear to support, who
		// cares if it gets cut off somewhere off screen anyway?
		_vsnprintf_s(amsg, maxstring, _TRUNCATE, fmt, ap_overlay);
		mbstowcs(wmsg, amsg, maxstring);

		EnterCriticalSectionPretty(&notices.lock);

		notices.notices[level].emplace_back(wmsg);
		has_notice = true;

		LeaveCriticalSection(&notices.lock);
	}

	va_end(ap_overlay);
	va_end(ap);
}
