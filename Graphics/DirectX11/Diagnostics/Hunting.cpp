#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include <algorithm>
#include <string>
#include <sstream>
#include <span>
#include <D3Dcompiler.h>
#include "Graphics/DirectX11/util.h"
#include "HLSLDecompiler/DecompileHLSL.h"
#include "Graphics/DirectX11/Input/input.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Core/Hunting/HuntingActions.h"
#include "Graphics/DirectX11/IniHandler.h"
#include "Graphics/DirectX11/Ini/Sections.h"
#include "D3D_Shaders/stdafx.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/FrameAnalysis.h"
#include "Graphics/DirectX11/Shaders/ShaderRegex.h"
#include "Graphics/DirectX11/Shaders/ShaderCache.h"
#include "ScreenGrab.h"
#include "wincodec.h"
#include <d3d11_3.h>
#include "Core/Logging/log.h"

static void _AnalyseFrameStop()
{
	G->analysis.analyse_frame = false;
	if (G->shaders.DumpUsage) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			DumpUsage(G->analysis.ANALYSIS_PATH);
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
	LogOverlayW(LOG_INFO, L"Frame analysis saved to %ls\n", G->analysis.ANALYSIS_PATH);
}

// Room for the log file names that the frame analysis code formats into MAX_PATH buffers.
static constexpr size_t FRAME_ANALYSIS_FILE_RESERVE = 32;

static void AnalyseFrame(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	FrameAnalysisContext *factx = nullptr;
	wchar_t subdir[MAX_PATH];
	time_t ltime;
	struct tm tm;

	if (!device)
		return;

	if (FAILED(device->GetD3D11Context()->QueryInterface(IID_FrameAnalysisContext, reinterpret_cast<void**>(&factx)))) {
		LogOverlay(LOG_DIRE, "Frame Analysis Context is missing: Restart the game with hunting enabled\n");
		return;
	}
	factx->Release();

	if (G->analysis.analyse_frame) {
		// Frame analysis key has been pressed again while FA was already in progress, abort:
		device->GetD3D11Context()->FrameAnalysisLog("----- Frame analysis aborted -----\n");
		LogOverlay(LOG_NOTICE, "Frame analysis aborted\n");
		return _AnalyseFrameStop();
	}

	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	time(&ltime);
	_localtime64_s(&tm, &ltime);
	wcsftime(subdir, MAX_PATH, L"FrameAnalysis-%Y-%m-%d-%H%M%S", &tm);

	const wstring path = install_path({ subdir });
	if (!check_path_length(path, L"the frame analysis directory", FRAME_ANALYSIS_FILE_RESERVE))
		return;

	LogInfoW(L"Frame analysis directory: %s\n", path.c_str());

	// Bail if the analysis directory already exists or can't be created.
	// This currently limits us to one / second, but that's probably enough.
	// We can always increase the granuality if needed.
	if (!CreateDirectoryEnsuringAccess(path.c_str())) {
		LogInfoW(L"Error creating frame analysis directory: %i\n", GetLastError());
		return;
	}

	wcscpy_s(G->analysis.ANALYSIS_PATH, path.c_str());

	G->analysis.cur_analyse_options = G->analysis.def_analyse_options;
	G->analysis.frame_analysis_seen_rts.clear();
	G->analysis.analyse_frame_no = 1;
	G->analysis.analyse_frame = true;
}

static void AnalyseFrameStop(void *private_data)
{
	// One of three places we can stop the frame analysis - the other is in the present call.
	// We use this one when analyse_options=hold.
	// We don't allow hold to be changed mid-frame due to potential for filename conflicts,
	// so use def_analyse_options:
	if (G->analysis.analyse_frame && (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)) {
		// Sice we now process input during a frame analysis session,
		// hold mode may have ended partway through a frame, and may not even have captured a complete frame.
		// Report how many complete frames it dumped so the user knows if they did it right at a glance.
		LogOverlay(LOG_NOTICE, "Frame analysis hold mode ended after %i complete frames\n",
				G->analysis.analyse_frame_no - 1);
		_AnalyseFrameStop();
	}
}

static void AnalysePerf(void *private_data)
{
	Profiling::mode = static_cast<Profiling::Mode>(static_cast<int>(Profiling::mode) + 1);

	if (Profiling::mode == Profiling::Mode::CTO_WARNING && (!G->config.implicit_post_checktextureoverride_used || Profiling::cto_warning.empty()))
		Profiling::mode = static_cast<Profiling::Mode>(static_cast<int>(Profiling::mode) + 1);

	if (Profiling::mode == Profiling::Mode::INVALID)
		Profiling::mode = Profiling::Mode::NONE;

	Profiling::text.clear();
	Profiling::text_revision++;
	Profiling::clear();
}

static void FreezePerf(void *private_data)
{
	if (Profiling::mode == Profiling::Mode::NONE)
		return;

	Profiling::freeze = !Profiling::freeze;

	if (Profiling::freeze)
		LogInfoW(L"%s", Profiling::text.c_str());
}

// Start with a fresh set of shaders in the scene - either called explicitly via keypress,
// or after no hunting for 1 minute (see comment in RunFrameActions).
// Caller must have taken G->locks.mCriticalSection (if enabled)
void TimeoutHuntingBuffers()
{
	xxmi::hunting::TimeoutHuntingBuffers(G->hunting);
	G->hunting_d3d11.mVisitedRenderTargets.clear();
}

// User has requested all shaders be re-enabled
static void DoneHunting(void *private_data)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	TimeoutHuntingBuffers();

	G->hunting.mSelectedPixelShader = -1;
	G->hunting.mSelectedPixelShaderPos = -1;
	G->hunting.mSelectedVertexShader = -1;
	G->hunting.mSelectedVertexShaderPos = -1;
	G->hunting.mSelectedComputeShader = -1;
	G->hunting.mSelectedComputeShaderPos = -1;
	G->hunting.mSelectedGeometryShader = -1;
	G->hunting.mSelectedGeometryShaderPos = -1;
	G->hunting.mSelectedDomainShader = -1;
	G->hunting.mSelectedDomainShaderPos = -1;
	G->hunting.mSelectedHullShader = -1;
	G->hunting.mSelectedHullShaderPos = -1;

	G->hunting.mSelectedRenderTargetPos = -1;
	G->hunting_d3d11.mSelectedRenderTarget = reinterpret_cast<ID3D11Resource *>(-1);
	G->hunting.mSelectedVertexBuffer = -1;
	G->hunting.mSelectedVertexBufferPos = -1;
	G->hunting.gSelectedVertexBufferSlotId = -1;
	G->hunting.mSelectedIndexBuffer = -1;
	G->hunting.mSelectedIndexBufferPos = -1;

	G->hunting.mSelectedPixelShader_VertexBuffer.clear();
	G->hunting.mSelectedPixelShader_IndexBuffer.clear();
	G->hunting.mSelectedVertexShader_VertexBuffer.clear();
	G->hunting.mSelectedVertexShader_IndexBuffer.clear();

	G->hunting.mSelectedVertexBuffer_PixelShader.clear();
	G->hunting.mSelectedIndexBuffer_PixelShader.clear();
	G->hunting.mSelectedVertexBuffer_VertexShader.clear();
	G->hunting.mSelectedIndexBuffer_VertexShader.clear();

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

static void register_selection_keys(const int repeat)
{
	const int noRepeat = 0;

	RegisterIniKeyBinding(L"Hunting", L"next_pixelshader", NextPixelShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_pixelshader", PrevPixelShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_pixelshader", MarkPixelShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_vertexbuffer", NextVertexBuffer, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_vertexbuffer", PrevVertexBuffer, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_vertexbuffer", MarkVertexBuffer, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_vertexbuffer_slot", NextVertexBufferSlot, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_vertexbuffer_slot", PrevVertexBufferSlot, nullptr, repeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_indexbuffer", NextIndexBuffer, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_indexbuffer", PrevIndexBuffer, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_indexbuffer", MarkIndexBuffer, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_vertexshader", NextVertexShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_vertexshader", PrevVertexShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_vertexshader", MarkVertexShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_computeshader", NextComputeShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_computeshader", PrevComputeShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_computeshader", MarkComputeShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_geometryshader", NextGeometryShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_geometryshader", PrevGeometryShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_geometryshader", MarkGeometryShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_domainshader", NextDomainShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_domainshader", PrevDomainShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_domainshader", MarkDomainShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_hullshader", NextHullShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_hullshader", PrevHullShader, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_hullshader", MarkHullShader, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"next_rendertarget", NextRenderTarget, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"previous_rendertarget", PrevRenderTarget, nullptr, repeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"mark_rendertarget", MarkRenderTarget, nullptr, noRepeat, nullptr);
}

// A reload from an ini with hunting enabled would otherwise leave its marking and overlay settings active.
static void ResetHuntingSettings()
{
	G->hunting.marking_mode = MarkingMode::INVALID;
	G->hunting.marking_actions = MarkingAction::INVALID;
	G->hunting.show_original_enabled = false;
	G->hunting.verbose_overlay = false;
	G->analysis.def_analyse_options = FrameAnalysisOptions::INVALID;
}

static int GetRepeatRate(const int default_rate)
{
	static constexpr int MAX_REPEAT_RATE = 1000;
	const int rate = GetIniInt(L"Hunting", L"repeat_rate", default_rate, nullptr);

	// 0 turns the key repeat off.
	if (rate >= 0 && rate <= MAX_REPEAT_RATE)
		return rate;

	const int clamped = std::clamp(rate, 1, MAX_REPEAT_RATE);
	IniWarning("repeat_rate: %d is outside 0-%d, using %d\n", rate, MAX_REPEAT_RATE, clamped);

	return clamped;
}

void ParseHuntingSection()
{
	wchar_t buf[MAX_PATH];
	int repeat = 8, noRepeat = 0;
	MarkingMode new_marking_mode;
	static MarkingMode prev_marking_mode = MarkingMode::INVALID;

	LogInfo("[Hunting]\n");
	G->hunting.hunting = GetIniInt(L"Hunting", L"hunting", 0, nullptr);

	// Number of frames a IB/VB buffer hash can remain in the overlay tracking cache without being encountered again before it is purged.
	// If >= 0, stale hashes are removed by PurgeStaleVisitedBufferHashes(),
	// once per frame at the start of D3D11SwapChain::Present().
	G->hunting.overlay_buffer_hash_lifetime = GetIniInt(L"Hunting", L"overlay_buffer_hash_lifetime", -1, nullptr);
	if (G->resources.track_region_hashes && G->hunting.overlay_buffer_hash_lifetime < 0)
		G->hunting.overlay_buffer_hash_lifetime = 0;

	// reload_config is registered even if not hunting - this allows us to turn on hunting in the ini dynamically without having to relaunch the game.
	// This can be useful in games that receive a significant performance hit with hunting on,
	// or where a broken effect is discovered while playing normally,
	// where it may not be easy/fast to find the effect again later.
	G->config.config_reloadable = RegisterIniKeyBinding(L"Hunting", L"reload_config", FlagConfigReload, nullptr, noRepeat, nullptr);
	G->config.config_reloadable |= RegisterIniKeyBinding(L"Hunting", L"wipe_user_config", FlagConfigReload, nullptr, noRepeat, reinterpret_cast<void*>(static_cast<intptr_t>(true)));

	// We're interested in performance measurements even in release mode
	// (possibly even especially in release mode),
	// particularly if we want a user to send us a screenshot of the profiling info:
	RegisterIniKeyBinding(L"Hunting", L"monitor_performance", AnalysePerf, nullptr, noRepeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"freeze_performance_monitor", FreezePerf, nullptr, noRepeat, nullptr);
	Profiling::interval = static_cast<INT64>(GetIniFloat(L"Hunting", L"monitor_performance_interval", 1.0f, nullptr) * 1000000);

	// Don't register hunting keys when hard disabled.
	// In this case the only way to turn hunting on is to edit the ini file and reload it.
	if (G->hunting.hunting == HUNTING_MODE_DISABLED) {
		// There are glitches related to ShaderRegex processing for reloaded inis and shader compilation with `hunting = 0` So we better make sure that hunting mode won't actually be ever fully disabled
		G->hunting.hunting = HUNTING_MODE_SOFT_DISABLED;

		ResetHuntingSettings();
		prev_marking_mode = MarkingMode::INVALID;
		return;
	}

	// Let's also allow an easy toggle of hunting itself, for speed and playability.
	RegisterIniKeyBinding(L"Hunting", L"toggle_hunting", xxmi::hunting::ToggleHunting, nullptr, noRepeat, nullptr);

	repeat = GetRepeatRate(repeat);

	// For a better user experience we avoid resetting the marking mode on config reload if the next_marking_mode key is enabled,
	// unless marking_mode was actually changed since the last config reload:
	new_marking_mode = GetIniEnumClass(L"Hunting", L"marking_mode", MarkingMode::INVALID, nullptr, MarkingModeNames);
	if (new_marking_mode != prev_marking_mode)
		G->hunting.marking_mode = prev_marking_mode = new_marking_mode;
	RegisterIniKeyBinding(L"Hunting", L"next_marking_mode", xxmi::hunting::NextMarkingMode, nullptr, noRepeat, nullptr);

	if (GetIniStringAndLog(L"Hunting", L"marking_actions", 0, buf, MAX_PATH)) {
		G->hunting.marking_actions = parse_enum_option_string<const wchar_t *, MarkingAction>
			(MarkingActionNames, buf, nullptr);
	} else
		G->hunting.marking_actions = MarkingAction::DEFAULT;

	register_selection_keys(repeat);

	RegisterIniKeyBinding(L"Hunting", L"done_hunting", DoneHunting, nullptr, noRepeat, nullptr);

	RegisterIniKeyBinding(L"Hunting", L"reload_fixes", ReloadFixes, nullptr, noRepeat, nullptr);

	G->hunting.show_original_enabled = RegisterIniKeyBinding(L"Hunting", L"show_original", xxmi::hunting::DisableFix, xxmi::hunting::EnableFix, noRepeat, nullptr);

	G->analysis.frame_analysis_registered = RegisterIniKeyBinding(L"Hunting", L"analyse_frame", AnalyseFrame, AnalyseFrameStop, noRepeat, nullptr);
	if (GetIniStringAndLog(L"Hunting", L"analyse_options", 0, buf, MAX_PATH)) {
		G->analysis.def_analyse_options = parse_enum_option_string<const wchar_t *, FrameAnalysisOptions>
			(FrameAnalysisOptionNames, buf, nullptr);
	} else
		G->analysis.def_analyse_options = FrameAnalysisOptions::INVALID;

	// Quick hacks to see if DX11 features that we only have limited support for are responsible for anything important:
	RegisterIniKeyBinding(L"Hunting", L"kill_deferred", xxmi::hunting::DisableDeferred, xxmi::hunting::EnableDeferred, noRepeat, nullptr);

	G->hunting.verbose_overlay = GetIniBool(L"Hunting", L"verbose_overlay", false, nullptr);

	G->resources.dump_mips = GetIniBool(L"Hunting", L"dump_mips", true, nullptr);
}

void RegisterVisitedIndexBuffer(uint32_t hash)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	xxmi::hunting::RegisterVisitedIndexBufferNoLock(G->hunting, G->timing.frame_no, hash);
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void RegisterVisitedVertexBuffer(uint32_t hash, uint32_t slot_id)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	xxmi::hunting::RegisterVisitedVertexBufferNoLock(G->hunting, G->timing.frame_no, hash, slot_id);
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void PurgeStaleVisitedBufferHashes(const xxmi::d3d11::D3D11Device* device)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	xxmi::hunting::PurgeStaleVisitedBuffers(G->hunting, G->timing.frame_no);
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Lost buffer hashes age out of the visited set, so a stale selection seeks the nearest remaining one.
template <typename ItemType>
static bool SeeksNearestBuffer(const char *type, const ItemType selected)
{
	return G->hunting.overlay_buffer_hash_lifetime >= 0 && selected && (strcmp(type, "vertex buffer") == 0 || strcmp(type, "index buffer") == 0);
}

template <typename ItemType>
static void HuntNext(const char *type, std::set<ItemType> *visited,
	ItemType *selected, int *selectedPos)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int size = static_cast<int>(visited->size());
	switch (xxmi::hunting::SelectNext(*visited, *selected, *selectedPos, SeeksNearestBuffer(type, *selected))) {
	case xxmi::hunting::CycleOutcome::TRAVERSED:
		LogInfo("> traversing to next %s #%d. Number of %ss in frame: %d\n",
			type, *selectedPos, type, size);
		break;
	case xxmi::hunting::CycleOutcome::STARTED:
		LogInfo("> starting at %s #%d. Number of %ss in frame: %d\n",
			type, *selectedPos, type, size);
		break;
	default:
		break;
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void NextVertexBuffer(void *private_data)
{
	HuntNext<uint32_t>("vertex buffer", &G->hunting.mVisitedVertexBuffers, &G->hunting.mSelectedVertexBuffer, &G->hunting.mSelectedVertexBufferPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexBuffer_PixelShader.clear();
	G->hunting.mSelectedVertexBuffer_VertexShader.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void NextIndexBuffer(void *private_data)
{
	HuntNext<uint32_t>("index buffer", &G->hunting.mVisitedIndexBuffers, &G->hunting.mSelectedIndexBuffer, &G->hunting.mSelectedIndexBufferPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedIndexBuffer_PixelShader.clear();
	G->hunting.mSelectedIndexBuffer_VertexShader.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void NextVertexBufferSlot(void* private_data)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int32_t& id = G->hunting.gSelectedVertexBufferSlotId;
	const uint32_t count = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;

	if (id < 0)
		id = 0;
	else if (static_cast<uint32_t>(id) >= count - 1)
		id = -1;
	else
		id++;

	G->hunting.mVisitedVertexBuffers.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	G->hunting.mSelectedVertexBufferPos = -1;
	G->hunting.gResetSelectedVertexBufferSlotId = true;

	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void NextPixelShader(void *private_data)
{
	HuntNext<UINT64>("pixel shader", &G->hunting.mVisitedPixelShaders, &G->hunting.mSelectedPixelShader, &G->hunting.mSelectedPixelShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedPixelShader_VertexBuffer.clear();
	G->hunting.mSelectedPixelShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void NextVertexShader(void *private_data)
{
	HuntNext<UINT64>("vertex shader", &G->hunting.mVisitedVertexShaders, &G->hunting.mSelectedVertexShader, &G->hunting.mSelectedVertexShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexShader_VertexBuffer.clear();
	G->hunting.mSelectedVertexShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void NextComputeShader(void *private_data)
{
	HuntNext<UINT64>("compute shader", &G->hunting.mVisitedComputeShaders, &G->hunting.mSelectedComputeShader, &G->hunting.mSelectedComputeShaderPos);
}
void NextGeometryShader(void *private_data)
{
	HuntNext<UINT64>("geometry shader", &G->hunting.mVisitedGeometryShaders, &G->hunting.mSelectedGeometryShader, &G->hunting.mSelectedGeometryShaderPos);
}
void NextDomainShader(void *private_data)
{
	HuntNext<UINT64>("domain shader", &G->hunting.mVisitedDomainShaders, &G->hunting.mSelectedDomainShader, &G->hunting.mSelectedDomainShaderPos);
}
void NextHullShader(void *private_data)
{
	HuntNext<UINT64>("hull shader", &G->hunting.mVisitedHullShaders, &G->hunting.mSelectedHullShader, &G->hunting.mSelectedHullShaderPos);
}
void NextRenderTarget(void *private_data)
{
	HuntNext<ID3D11Resource *>("render target", &G->hunting_d3d11.mVisitedRenderTargets, &G->hunting_d3d11.mSelectedRenderTarget, &G->hunting.mSelectedRenderTargetPos);
}

template <typename ItemType>
static void HuntPrev(const char *type, std::set<ItemType> *visited,
		ItemType *selected, int *selectedPos)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int size = static_cast<int>(visited->size());
	switch (xxmi::hunting::SelectPrev(*visited, *selected, *selectedPos, SeeksNearestBuffer(type, *selected))) {
	case xxmi::hunting::CycleOutcome::TRAVERSED:
		LogInfo("> traversing to previous %s shader #%d. Number of %s shaders in frame: %d\n",
				type, *selectedPos, type, size);
		break;
	case xxmi::hunting::CycleOutcome::STARTED:
		LogInfo("> starting at %s shader #%d. Number of %s shaders in frame: %d\n",
				type, *selectedPos, type, size);
		break;
	default:
		break;
	}

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void PrevVertexBuffer(void *private_data)
{
	if (G->hunting.mVisitedVertexBuffers.size() == 0 || G->hunting.mSelectedVertexBufferPos <= 0) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		G->hunting.mSelectedVertexBuffer = UINT32_MAX;
		G->hunting.mSelectedVertexBufferPos = INT_MAX;
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
	else {
		HuntPrev<uint32_t>("vertex buffer", &G->hunting.mVisitedVertexBuffers, &G->hunting.mSelectedVertexBuffer, &G->hunting.mSelectedVertexBufferPos);
	}

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexBuffer_PixelShader.clear();
	G->hunting.mSelectedVertexBuffer_VertexShader.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void PrevVertexBufferSlot(void* private_data)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	int32_t& id = G->hunting.gSelectedVertexBufferSlotId;
	const uint32_t count = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;

	if (id < 0)
		id = count - 1;
	else if (id == 0)
		id = -1;
	else
		id--;

	G->hunting.mVisitedVertexBuffers.clear();
	G->hunting.gVisitedVertexBufferSlotIds.clear();
	G->hunting.mSelectedVertexBufferPos = -1;
	G->hunting.gResetSelectedVertexBufferSlotId = true;

	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void PrevIndexBuffer(void *private_data)
{
	if (G->hunting.mVisitedIndexBuffers.size() == 0 || G->hunting.mSelectedIndexBufferPos <= 0) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		G->hunting.mSelectedIndexBuffer = UINT32_MAX;
		G->hunting.mSelectedIndexBufferPos = INT_MAX;
		LeaveCriticalSection(&G->locks.mCriticalSection);
	} else {
		HuntPrev<uint32_t>("index buffer", &G->hunting.mVisitedIndexBuffers, &G->hunting.mSelectedIndexBuffer, &G->hunting.mSelectedIndexBufferPos);
	}

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedIndexBuffer_PixelShader.clear();
	G->hunting.mSelectedIndexBuffer_VertexShader.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void PrevPixelShader(void *private_data)
{
	HuntPrev<UINT64>("pixel shader", &G->hunting.mVisitedPixelShaders, &G->hunting.mSelectedPixelShader, &G->hunting.mSelectedPixelShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedPixelShader_VertexBuffer.clear();
	G->hunting.mSelectedPixelShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void PrevVertexShader(void *private_data)
{
	HuntPrev<UINT64>("vertex shader", &G->hunting.mVisitedVertexShaders, &G->hunting.mSelectedVertexShader, &G->hunting.mSelectedVertexShaderPos);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	G->hunting.mSelectedVertexShader_VertexBuffer.clear();
	G->hunting.mSelectedVertexShader_IndexBuffer.clear();
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
void PrevComputeShader(void *private_data)
{
	HuntPrev<UINT64>("compute shader", &G->hunting.mVisitedComputeShaders, &G->hunting.mSelectedComputeShader, &G->hunting.mSelectedComputeShaderPos);
}
void PrevGeometryShader(void *private_data)
{
	HuntPrev<UINT64>("geometry shader", &G->hunting.mVisitedGeometryShaders, &G->hunting.mSelectedGeometryShader, &G->hunting.mSelectedGeometryShaderPos);
}
void PrevDomainShader(void *private_data)
{
	HuntPrev<UINT64>("domain shader", &G->hunting.mVisitedDomainShaders, &G->hunting.mSelectedDomainShader, &G->hunting.mSelectedDomainShaderPos);
}
void PrevHullShader(void *private_data)
{
	HuntPrev<UINT64>("hull shader", &G->hunting.mVisitedHullShaders, &G->hunting.mSelectedHullShader, &G->hunting.mSelectedHullShaderPos);
}
void PrevRenderTarget(void *private_data)
{
	HuntPrev<ID3D11Resource *>("render target", &G->hunting_d3d11.mVisitedRenderTargets, &G->hunting_d3d11.mSelectedRenderTarget, &G->hunting.mSelectedRenderTargetPos);
}

// Make a snapshot of the backbuffer, with the current shader disabled, as a good piece of documentation.  The name will include the hash code, making a direct shader reference.
template <typename HashType>
static void SimpleScreenShot(xxmi::d3d11::D3D11Device *pDevice, const HashType hash, const char *shaderType)
{
	wchar_t fullName[MAX_PATH];
	ID3D11Texture2D *backBuffer;
	xxmi::d3d11::D3D11SwapChain *swapchain = pDevice->GetSwapChain();
	const int hash_len = sizeof(HashType) * 2;

	if (!G->shaders.SHADER_PATH[0]) {
		LogOverlay(LOG_WARNING, "> override_directory is not set in [Rendering], so the screenshot is not saved\n");
		return;
	}

	if (!swapchain) {
		LogOverlay(LOG_DIRE, "marking_actions=mono_snapshot: Unable to get back buffer\n");
		return;
	}

	// CoInitialize must be called for WIC to work.  We can call it multiple times, it will
	// return the S_FALSE if it's already inited.
	if (!EnsureCOM())
		LogInfo("*** Overlay call CoInitializeEx failed\n");

	HRESULT hr = swapchain->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<LPVOID*>(&backBuffer));
	if (SUCCEEDED(hr))
	{
		swprintf_s(fullName, MAX_PATH, L"%ls\\%0*llx-%S.jpg", G->shaders.SHADER_PATH, hash_len, static_cast<UINT64>(hash), shaderType);
		hr = DirectX::SaveWICTextureToFile(pDevice->GetPassThroughOrigContext1(), backBuffer, GUID_ContainerFormatJpeg, fullName);
		backBuffer->Release();
	}

	LogInfoW(L"  SimpleScreenShot on Mark: %s, result: %d\n", fullName, hr);
}

template <typename HashType>
static void MarkingScreenShots(const HashType hash, const char *short_type)
{
	if (!hash || hash == static_cast<HashType>(-1))
		return;

	if ((G->hunting.marking_actions & MarkingAction::SS_IF_PINK) &&
	   !(G->hunting.marking_mode == MarkingMode::PINK))
		return;

	// Let's now make a screen shot of the backbuffer as a good way to remember what the HLSL affects.
	// This will be with it disabled in the picture.
	if (G->hunting.marking_actions & MarkingAction::MONO_SS) {
		xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

		if (device)
			SimpleScreenShot(device, hash, short_type);
	}
}

template <typename HashType>
static void HashToClipboard(const char *type, HashType hash)
{
	HGLOBAL hMem;
	const int hash_len = sizeof(HashType) * 2;
	const size_t nt_len = hash_len + 1;

	if (!hash || hash == static_cast<HashType>(-1))
		return;

	hMem = GlobalAlloc(GMEM_MOVEABLE, nt_len);
	if (!hMem)
		goto err;

	_snprintf_s(static_cast<char*>(GlobalLock(hMem)), nt_len, nt_len, "%0*llx", hash_len, static_cast<UINT64>(hash));
	GlobalUnlock(hMem);

	if (!OpenClipboard(nullptr))
		goto err_free;

	EmptyClipboard();

	if (!SetClipboardData(CF_TEXT, hMem))
		goto err_free;

	// The system now owns hMem - we must not free it
	CloseClipboard();

	LogOverlay(LOG_INFO, "> %s hash %0*llx copied to clipboard\n", type, hash_len, static_cast<UINT64>(hash));
	return;

err_free:
	GlobalFree(hMem);
err:
	LogOverlay(LOG_WARNING, "> error copying %s hash %0*llx to clipboard\n", type, hash_len, static_cast<UINT64>(hash));
}

void MarkVertexBuffer(void *private_data)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("vertex buffer", G->hunting.mSelectedVertexBuffer);

	MarkingScreenShots(G->hunting.mSelectedVertexBuffer, "vb");

	LogInfo(">>>> Vertex buffer marked: vertex buffer hash = %08x\n", G->hunting.mSelectedVertexBuffer);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedVertexBuffer_PixelShader.begin(); i != G->hunting.mSelectedVertexBuffer_PixelShader.end(); ++i)
		LogInfo("     visited pixel shader hash = %016I64x\n", *i);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedVertexBuffer_VertexShader.begin(); i != G->hunting.mSelectedVertexBuffer_VertexShader.end(); ++i)
		LogInfo("     visited vertex shader hash = %016I64x\n", *i);

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void MarkIndexBuffer(void *private_data)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("index buffer", G->hunting.mSelectedIndexBuffer);

	MarkingScreenShots(G->hunting.mSelectedIndexBuffer, "ib");

	LogInfo(">>>> Index buffer marked: index buffer hash = %08x\n", G->hunting.mSelectedIndexBuffer);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedIndexBuffer_PixelShader.begin(); i != G->hunting.mSelectedIndexBuffer_PixelShader.end(); ++i)
		LogInfo("     visited pixel shader hash = %016I64x\n", *i);
	for (std::set<UINT64>::iterator i = G->hunting.mSelectedIndexBuffer_VertexShader.begin(); i != G->hunting.mSelectedIndexBuffer_VertexShader.end(); ++i)
		LogInfo("     visited vertex shader hash = %016I64x\n", *i);

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

static bool MarkShaderBegin(const char *type, UINT64 selected)
{
	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return false;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	LogInfo(">>>> %s marked: %s hash = %016I64x\n", type, type, selected);

	return true;
}
static void MarkShaderEnd(const char *long_type, const char *short_type, const UINT64 selected)
{
	// Clears any notices currently displayed on the overlay.
	// This ensures that any notices that haven't timed out yet
	// (e.g. from a previous failed dump attempt) are removed,
	// so that the only messages displayed will be relevant to the current dump attempt.
	ClearNotices();

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard(long_type, selected);

	MarkingScreenShots(selected, short_type);

	// We always test if a shader is already dumped even if neither HLSL or asm dumping is enabled,
	// as this provides useful feedback on the overlay and touches the shader timestamp if it exists:
	if (!shader_already_dumped(selected, short_type)) {
		if (G->hunting.marking_actions & MarkingAction::DUMP_MASK) {
			// Copy marked shader to ShaderFixes
			CopyToFixes(selected);
		}
	}

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void MarkPixelShader(void *private_data)
{
	if (!MarkShaderBegin("pixel shader", G->hunting.mSelectedPixelShader))
		return;

	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedPixelShader_VertexBuffer.begin(); i != G->hunting.mSelectedPixelShader_VertexBuffer.end(); ++i)
		LogInfo("     visited vertex buffer hash = %08x\n", *i);
	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedPixelShader_IndexBuffer.begin(); i != G->hunting.mSelectedPixelShader_IndexBuffer.end(); ++i)
		LogInfo("     visited index buffer hash = %08x\n", *i);
	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mPixelShaderInfo[G->hunting.mSelectedPixelShader].PeerShaders.begin(); i != G->shaders_d3d11.mPixelShaderInfo[G->hunting.mSelectedPixelShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("pixel shader", "ps", G->hunting.mSelectedPixelShader);
}

void MarkVertexShader(void *private_data)
{
	if (!MarkShaderBegin("vertex shader", G->hunting.mSelectedVertexShader))
		return;

	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedVertexShader_VertexBuffer.begin(); i != G->hunting.mSelectedVertexShader_VertexBuffer.end(); ++i)
		LogInfo("     visited vertex buffer hash = %08lx\n", *i);
	for (std::set<uint32_t>::iterator i = G->hunting.mSelectedVertexShader_IndexBuffer.begin(); i != G->hunting.mSelectedVertexShader_IndexBuffer.end(); ++i)
		LogInfo("     visited index buffer hash = %08lx\n", *i);
	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mVertexShaderInfo[G->hunting.mSelectedVertexShader].PeerShaders.begin(); i != G->shaders_d3d11.mVertexShaderInfo[G->hunting.mSelectedVertexShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("vertex shader", "vs", G->hunting.mSelectedVertexShader);
}

void MarkComputeShader(void *private_data)
{
	if (!MarkShaderBegin("compute shader", G->hunting.mSelectedComputeShader))
		return;
	MarkShaderEnd("computer shader", "cs", G->hunting.mSelectedComputeShader);
}

void MarkGeometryShader(void *private_data)
{
	if (!MarkShaderBegin("geometry shader", G->hunting.mSelectedGeometryShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mGeometryShaderInfo[G->hunting.mSelectedGeometryShader].PeerShaders.begin(); i != G->shaders_d3d11.mGeometryShaderInfo[G->hunting.mSelectedGeometryShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("geometry shader", "gs", G->hunting.mSelectedGeometryShader);
}

void MarkDomainShader(void *private_data)
{
	if (!MarkShaderBegin("domain shader", G->hunting.mSelectedDomainShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mDomainShaderInfo[G->hunting.mSelectedDomainShader].PeerShaders.begin(); i != G->shaders_d3d11.mDomainShaderInfo[G->hunting.mSelectedDomainShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("domain shader", "ds", G->hunting.mSelectedDomainShader);
}

void MarkHullShader(void *private_data)
{
	if (!MarkShaderBegin("hull shader", G->hunting.mSelectedHullShader))
		return;

	for (std::set<UINT64>::iterator i = G->shaders_d3d11.mHullShaderInfo[G->hunting.mSelectedHullShader].PeerShaders.begin(); i != G->shaders_d3d11.mHullShaderInfo[G->hunting.mSelectedHullShader].PeerShaders.end(); ++i)
		LogInfo("     visited peer shader hash = %016I64x\n", *i);

	MarkShaderEnd("hull shader", "hs", G->hunting.mSelectedHullShader);
}

static uint32_t LogRenderTarget(ID3D11Resource *target, const char *log_prefix)
{
	char buf[256];

	if (!target || target == reinterpret_cast<ID3D11Resource *>(static_cast<intptr_t>(-1)))
	{
		LogInfo("No render target selected for marking\n");
		return 0;
	}

	EnterCriticalSectionPretty(&G->locks.mResourcesLock);
	const uint32_t hash = G->resources_d3d11.mResources[target].hash;
	const uint32_t orig_hash = G->resources_d3d11.mResources[target].orig_hash;
	LeaveCriticalSection(&G->locks.mResourcesLock);
	struct ResourceHashInfo &info = G->resources_d3d11.mResourceInfo[orig_hash];
	StrResourceDesc(buf, 256, info);
	LogInfo("%srender target handle = %p, hash = %08lx, orig_hash = %08lx, %s\n",
		log_prefix, target, hash, orig_hash, buf);

	return orig_hash;
}

void MarkRenderTarget(void *private_data)
{
	uint32_t hash;

	if (G->hunting.hunting != HUNTING_MODE_ENABLED)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	hash = LogRenderTarget(G->hunting_d3d11.mSelectedRenderTarget, ">>>> Render target marked: ");
	for (std::set<ID3D11Resource *>::iterator i = G->hunting_d3d11.mSelectedRenderTargetSnapshotList.begin(); i != G->hunting_d3d11.mSelectedRenderTargetSnapshotList.end(); ++i)
		LogRenderTarget(*i, "       ");

	if (G->shaders.DumpUsage)
		DumpUsage(nullptr);

	if (G->hunting.marking_actions & MarkingAction::CLIPBOARD)
		HashToClipboard("render target", hash);

	MarkingScreenShots(hash, "rt");

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

// Records the hash of this shader resource view for later lookup. Returns the handle to the resource,
// but be aware that it no longer has a reference and should only be used for map lookups.
ID3D11Resource* xxmi::d3d11::D3D11Context::RecordResourceViewStats(ID3D11View *view, std::set<uint32_t> *resource_info)
{
	ID3D11Resource *resource = nullptr;
	uint32_t orig_hash = 0;

	if (!view)
		return nullptr;

	view->GetResource(&resource);
	if (!resource)
		return nullptr;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		// We are using the original resource hash for stat collection - things get tricky otherwise
		orig_hash = GetOrigResourceHash(resource);

		resource->Release();

		if (orig_hash)
			resource_info->insert(orig_hash);

	LeaveCriticalSection(&G->locks.mCriticalSection);

	return resource;
}

static ResourceSnapshot SnapshotResource(ID3D11Resource *handle)
{
	uint32_t hash = 0, orig_hash = 0;

	const ResourceHandleInfo *info = GetResourceHandleInfo(handle);
	if (info) {
		hash = info->hash;
		orig_hash = info->orig_hash;
	}

	return ResourceSnapshot(handle, hash, orig_hash);
}

void xxmi::d3d11::D3D11Context::_RecordShaderResourceUsage(ShaderInfoData *shader_info, ID3D11ShaderResourceView *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT])
{
	ID3D11Resource *resource;
	int i;

	for (i = 0; i < D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT; i++) {
		if (views[i]) {
			resource = RecordResourceViewStats(views[i], &G->resources.mShaderResourceInfo);
			if (resource)
				shader_info->ResourceRegisters[i].insert(SnapshotResource(resource));
			views[i]->Release();
		}
	}
}

void xxmi::d3d11::D3D11Context::RecordPeerShaders(std::set<UINT64> *PeerShaders, const UINT64 this_shader_hash) const
{
	if (mCurrentVertexShader && mCurrentVertexShader != this_shader_hash)
		PeerShaders->insert(mCurrentVertexShader);

	if (mCurrentHullShader && mCurrentHullShader != this_shader_hash)
		PeerShaders->insert(mCurrentHullShader);

	if (mCurrentDomainShader && mCurrentDomainShader != this_shader_hash)
		PeerShaders->insert(mCurrentDomainShader);

	if (mCurrentGeometryShader && mCurrentGeometryShader != this_shader_hash)
		PeerShaders->insert(mCurrentGeometryShader);

	if (mCurrentPixelShader && mCurrentPixelShader != this_shader_hash)
		PeerShaders->insert(mCurrentPixelShader);
}

template <void (__stdcall ID3D11DeviceContext::*GetShaderResources)(THIS_
		UINT StartSlot,
		UINT NumViews,
		ID3D11ShaderResourceView **ppShaderResourceViews)>
void xxmi::d3d11::D3D11Context::RecordShaderResourceUsage(std::map<UINT64, ShaderInfoData> &ShaderInfo, const UINT64 currentShader)
{
	ID3D11ShaderResourceView *views[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
	ShaderInfoData *info;

	(_orig->*GetShaderResources)(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, views);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		info = &ShaderInfo[currentShader];
		_RecordShaderResourceUsage(info, views);
		RecordPeerShaders(&info->PeerShaders, currentShader);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Context::RecordGraphicsShaderStats()
{
	ID3D11UnorderedAccessView *uavs[D3D11_1_UAV_SLOT_COUNT]; // DX11: 8, DX11.1: 64
	UINT selectedRenderTargetPos;
	ShaderInfoData *info;
	ID3D11Resource *resource;
	UINT i;
	Profiling::State profiling_state;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	if (mCurrentVertexShader) {
		RecordShaderResourceUsage<&ID3D11DeviceContext::VSGetShaderResources>
			(G->shaders_d3d11.mVertexShaderInfo, mCurrentVertexShader);
	}

	if (mCurrentHullShader) {
		RecordShaderResourceUsage<&ID3D11DeviceContext::HSGetShaderResources>
			(G->shaders_d3d11.mHullShaderInfo, mCurrentHullShader);
	}

	if (mCurrentDomainShader) {
		RecordShaderResourceUsage<&ID3D11DeviceContext::DSGetShaderResources>
			(G->shaders_d3d11.mDomainShaderInfo, mCurrentDomainShader);
	}

	if (mCurrentGeometryShader) {
		RecordShaderResourceUsage<&ID3D11DeviceContext::GSGetShaderResources>
			(G->shaders_d3d11.mGeometryShaderInfo, mCurrentGeometryShader);
	}

	if (mCurrentPixelShader) {
		// This API is poorly designed, because we have to know the current UAV start slot.
		OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, mCurrentPSUAVStartSlot, mCurrentPSNumUAVs, uavs);

		RecordShaderResourceUsage<&ID3D11DeviceContext::PSGetShaderResources>
			(G->shaders_d3d11.mPixelShaderInfo, mCurrentPixelShader);

		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			info = &G->shaders_d3d11.mPixelShaderInfo[mCurrentPixelShader];

			for (selectedRenderTargetPos = 0; selectedRenderTargetPos < mCurrentRenderTargets.size(); ++selectedRenderTargetPos) {
				if (selectedRenderTargetPos >= info->RenderTargets.size())
					info->RenderTargets.push_back(std::set<ResourceSnapshot>());

				info->RenderTargets[selectedRenderTargetPos].insert(SnapshotResource(mCurrentRenderTargets[selectedRenderTargetPos]));
			}

			if (mCurrentDepthTarget)
				info->DepthTargets.insert(SnapshotResource(mCurrentDepthTarget));

			if (mCurrentPSNumUAVs) {
				for (i = 0; i < mCurrentPSNumUAVs; i++) {
					if (uavs[i]) {
						resource = RecordResourceViewStats(uavs[i], &G->resources.mUnorderedAccessInfo);
						if (resource)
							info->UAVs[i + mCurrentPSUAVStartSlot].insert(SnapshotResource(resource));

						uavs[i]->Release();
					}
				}
			}
		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::stat_overhead);
}

void xxmi::d3d11::D3D11Context::RecordComputeShaderStats()
{
	ID3D11ShaderResourceView *srvs[D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT];
	ID3D11UnorderedAccessView *uavs[D3D11_1_UAV_SLOT_COUNT]; // DX11: 8, DX11.1: 64
	ShaderInfoData *info;
	const D3D_FEATURE_LEVEL level = mOrigDevice1->GetFeatureLevel();
	const UINT num_uavs = (level >= D3D_FEATURE_LEVEL_11_1 ? D3D11_1_UAV_SLOT_COUNT : D3D11_PS_CS_UAV_REGISTER_COUNT);
	ID3D11Resource *resource;
	UINT i;
	Profiling::State profiling_state;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	_orig->CSGetShaderResources(0, D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT, srvs);
	_orig->CSGetUnorderedAccessViews(0, num_uavs, uavs);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		info = &G->shaders_d3d11.mComputeShaderInfo[mCurrentComputeShader];
		_RecordShaderResourceUsage(info, srvs);

		for (i = 0; i < num_uavs; i++) {
			if (uavs[i]) {
				resource = RecordResourceViewStats(uavs[i], &G->resources.mUnorderedAccessInfo);
				if (resource)
					info->UAVs[i].insert(SnapshotResource(resource));

				uavs[i]->Release();
			}
		}

		if (Profiling::mode == Profiling::Mode::SUMMARY)
			Profiling::end(&profiling_state, &Profiling::stat_overhead);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Context::RecordRenderTargetInfo(ID3D11RenderTargetView *target, const UINT view_num)
{
	D3D11_RENDER_TARGET_VIEW_DESC desc;
	ID3D11Resource *resource = nullptr;
	uint32_t orig_hash = 0;

	target->GetDesc(&desc);

	LogDebug("  View #%d, Format = %d, Is2D = %d\n",
		view_num, desc.Format, D3D11_RTV_DIMENSION_TEXTURE2D == desc.ViewDimension);

	target->GetResource(&resource);
	if (!resource)
		return;

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		// We are using the original resource hash for stat collection - things get tricky otherwise
		orig_hash = GetOrigResourceHash(static_cast<ID3D11Texture2D *>(resource));

		resource->Release();

		if (!resource)
			goto out_unlock;

		mCurrentRenderTargets.push_back(resource);
		G->hunting_d3d11.mVisitedRenderTargets.insert(resource);
		G->resources.mRenderTargetInfo.insert(orig_hash);

out_unlock:
	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Context::RecordDepthStencil(ID3D11DepthStencilView *target)
{
	D3D11_DEPTH_STENCIL_VIEW_DESC desc;
	ID3D11Resource *resource = nullptr;
	uint32_t orig_hash = 0;

	if (!target)
		return;

	target->GetResource(&resource);
	if (!resource)
		return;

	target->GetDesc(&desc);

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		// We are using the original resource hash for stat collection - things get tricky otherwise
		orig_hash = GetOrigResourceHash(resource);

		resource->Release();

		mCurrentDepthTarget = resource;
		G->resources.mDepthTargetInfo.insert(orig_hash);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IASetVertexBuffers(THIS_
	/* [annotation] */
	__in_range(0, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - 1)  UINT StartSlot,
	/* [annotation] */
	__in_range(0, D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT - StartSlot)  UINT NumBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers)  ID3D11Buffer *const *ppVertexBuffers,
	/* [annotation] */
	__in_ecount(NumBuffers)  const UINT *pStrides,
	/* [annotation] */
	__in_ecount(NumBuffers)  const UINT *pOffsets)
{
	 _orig->IASetVertexBuffers(StartSlot, NumBuffers, ppVertexBuffers, pStrides, pOffsets);
	mTracker.RecordVertexBuffers(StartSlot, NumBuffers, ppVertexBuffers, pStrides, pOffsets);

	 if (G->resources.track_game_bindings)
		 mGameBindings.SetVertexBuffers(StartSlot, NumBuffers, ppVertexBuffers, pStrides, pOffsets);

	 // Register hashes of vertex buffers for browsing in Shader Hunting Mode.
	 if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
		 EnterCriticalSectionPretty(&G->locks.mCriticalSection);
		 for (UINT i = StartSlot; (i < StartSlot + NumBuffers) && (i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT); i++) {
			 const UINT idx = i - StartSlot;
			 if (ppVertexBuffers && ppVertexBuffers[idx]) {
				 mCurrentVertexBuffers[i] = GetResourceHash(ppVertexBuffers[idx]);
				 // When hunting, save this hash as a visited vertex buffer to cycle through.
				 xxmi::hunting::RegisterVisitedVertexBufferNoLock(G->hunting, G->timing.frame_no, mCurrentVertexBuffers[i], i);
			 } else {
				 mCurrentVertexBuffers[i] = 0;
			 }
		 }
		 LeaveCriticalSection(&G->locks.mCriticalSection);
	 }

	 // Store raw binding for current vertex buffers. Usage:
	 // 1. For vertex buffer region hashes support in Shader Hunting Mode (to calculate region hash in BeforeDraw, with its draw context).
	 if (G->resources.track_region_hashes) {
		 for (UINT i = StartSlot; (i < StartSlot + NumBuffers) && (i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT); i++) {
			const UINT idx = i - StartSlot;
			if (ppVertexBuffers && ppVertexBuffers[idx]) {
				mCurrentVertexBuffersBindings[i].buffer = ppVertexBuffers[idx];
				mCurrentVertexBuffersBindings[i].offset = pOffsets ? pOffsets[idx] : 0;
				mCurrentVertexBuffersBindings[i].stride = pStrides ? pStrides[idx] : 0;
			}
		 }
	 }
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IASetIndexBuffer(THIS_
	/* [annotation] */
	__in_opt ID3D11Buffer *pIndexBuffer,
	/* [annotation] */
	__in DXGI_FORMAT Format,
	/* [annotation] */
	__in  UINT Offset)
{
	_orig->IASetIndexBuffer(pIndexBuffer, Format, Offset);
	mTracker.RecordIndexBuffer(pIndexBuffer, Format, Offset);

	if (G->resources.track_game_bindings)
		mGameBindings.SetIndexBuffer(pIndexBuffer, Format, Offset);

	// Register hash of index buffer for browsing in Shader Hunting Mode.
	if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
		if (pIndexBuffer) {
			mCurrentIndexBuffer = GetResourceHash(pIndexBuffer);
			// When hunting, save this hash as a visited index buffer to cycle through.
			RegisterVisitedIndexBuffer(mCurrentIndexBuffer);
		} else {
			mCurrentIndexBuffer = 0;
		}
	}

	// Store raw binding for current index buffer. Usage:
	// 1. For index buffer region hashes support in Shader Hunting Mode (to calculate region hash in BeforeDraw, with its draw context).
	// 2. For implicit index buffer tracking (to call IASetIndexBuffer in BeforeDraw of next draws without IB explicitly set).
	if (G->resources.track_region_hashes || G->resources.track_implicit_index_buffers) {
		mCurrentIndexBufferBinding.buffer = pIndexBuffer;
		mCurrentIndexBufferBinding.format = Format;
		mCurrentIndexBufferBinding.offset = Offset;
		mCurrentIndexBufferBinding.is_explicit = true;
	}
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMSetRenderTargets(THIS_
	/* [annotation] */
	__in_range(0, D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT)  UINT NumViews,
	/* [annotation] */
	__in_ecount_opt(NumViews) ID3D11RenderTargetView *const *ppRenderTargetViews,
	/* [annotation] */
	__in_opt ID3D11DepthStencilView *pDepthStencilView)
{
	Profiling::State profiling_state;

	if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);
			mCurrentRenderTargets.clear();
			mCurrentDepthTarget = nullptr;
			mCurrentPSNumUAVs = 0;
		LeaveCriticalSection(&G->locks.mCriticalSection);

		if (G->shaders.DumpUsage) {
			if (Profiling::mode == Profiling::Mode::SUMMARY)
				Profiling::start(&profiling_state);

			if (ppRenderTargetViews) {
				for (UINT i = 0; i < NumViews; ++i) {
					if (!ppRenderTargetViews[i])
						continue;
					RecordRenderTargetInfo(ppRenderTargetViews[i], i);
				}
			}

			RecordDepthStencil(pDepthStencilView);

			if (Profiling::mode == Profiling::Mode::SUMMARY)
				Profiling::end(&profiling_state, &Profiling::stat_overhead);
		}
	}

	_orig->OMSetRenderTargets(NumViews, ppRenderTargetViews, pDepthStencilView);
	mTracker.RecordRenderTargets(NumViews, ppRenderTargetViews, pDepthStencilView);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::OMSetRenderTargetsAndUnorderedAccessViews(THIS_
	/* [annotation] */
	__in  UINT NumRTVs,
	/* [annotation] */
	__in_ecount_opt(NumRTVs) ID3D11RenderTargetView *const *ppRenderTargetViews,
	/* [annotation] */
	__in_opt ID3D11DepthStencilView *pDepthStencilView,
	/* [annotation] */
	__in_range(0, D3D11_PS_CS_UAV_REGISTER_COUNT - 1)  UINT UAVStartSlot,
	/* [annotation] */
	__in  UINT NumUAVs,
	/* [annotation] */
	__in_ecount_opt(NumUAVs) ID3D11UnorderedAccessView *const *ppUnorderedAccessViews,
	/* [annotation] */
	__in_ecount_opt(NumUAVs)  const UINT *pUAVInitialCounts)
{
	Profiling::State profiling_state;

	if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		if (NumRTVs != D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL) {
			mCurrentRenderTargets.clear();
			mCurrentDepthTarget = nullptr;
			if (G->shaders.DumpUsage) {
				if (Profiling::mode == Profiling::Mode::SUMMARY)
					Profiling::start(&profiling_state);

				if (ppRenderTargetViews) {
					for (UINT i = 0; i < NumRTVs; ++i) {
						if (ppRenderTargetViews[i])
							RecordRenderTargetInfo(ppRenderTargetViews[i], i);
					}
				}
				RecordDepthStencil(pDepthStencilView);

				if (Profiling::mode == Profiling::Mode::SUMMARY)
					Profiling::end(&profiling_state, &Profiling::stat_overhead);
			}
		}

		if (NumUAVs != D3D11_KEEP_UNORDERED_ACCESS_VIEWS) {
			mCurrentPSUAVStartSlot = UAVStartSlot;
			mCurrentPSNumUAVs = NumUAVs;
			// TODO: Record UAV stats
		}

		LeaveCriticalSection(&G->locks.mCriticalSection);
	}

	_orig->OMSetRenderTargetsAndUnorderedAccessViews(NumRTVs, ppRenderTargetViews, pDepthStencilView,
		UAVStartSlot, NumUAVs, ppUnorderedAccessViews, pUAVInitialCounts);
	mTracker.RecordRenderTargetsAndUavs(NumRTVs, ppRenderTargetViews, pDepthStencilView,
		UAVStartSlot, NumUAVs, ppUnorderedAccessViews);
}
