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

static void AnalyseFrame(void *private_data)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	FrameAnalysisContext *factx = nullptr;
	wchar_t path[MAX_PATH], subdir[MAX_PATH];
	time_t ltime;
	struct tm tm;

	if (!device)
		return;

	if (FAILED(device->GetD3D11Context()->QueryInterface(IID_FrameAnalysisContext, (void**)&factx))) {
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

	if (!GetModuleFileName(migoto_handle, path, MAX_PATH))
		return;
	wcsrchr(path, L'\\')[1] = 0;
	wcscat_s(path, MAX_PATH, subdir);

	LogInfoW(L"Frame analysis directory: %s\n", path);

	// Bail if the analysis directory already exists or can't be created.
	// This currently limits us to one / second, but that's probably enough. We can always increase the granuality if needed.
	if (!CreateDirectoryEnsuringAccess(path)) {
		LogInfoW(L"Error creating frame analysis directory: %i\n", GetLastError());
		return;
	}

	wcscpy(G->analysis.ANALYSIS_PATH, path);

	G->analysis.cur_analyse_options = G->analysis.def_analyse_options;
	G->analysis.frame_analysis_seen_rts.clear();
	G->analysis.analyse_frame_no = 1;
	G->analysis.analyse_frame = true;
}

static void AnalyseFrameStop(void *private_data)
{
	// One of three places we can stop the frame analysis - the other is in the present call. We use this one when analyse_options=hold.
	// We don't allow hold to be changed mid-frame due to potential for filename conflicts, so use def_analyse_options:
	if (G->analysis.analyse_frame && (G->analysis.def_analyse_options & FrameAnalysisOptions::HOLD)) {
		// Sice we now process input during a frame analysis session,
		// hold mode may have ended partway through a frame, and may not even have captured a complete frame. Report how many complete frames it dumped so the user knows if they did it right at a glance.
		LogOverlay(LOG_NOTICE, "Frame analysis hold mode ended after %i complete frames\n",
				G->analysis.analyse_frame_no - 1);
		_AnalyseFrameStop();
	}
}

static void AnalysePerf(void *private_data)
{
	Profiling::mode = (Profiling::Mode)((int)Profiling::mode + 1);

	if (Profiling::mode == Profiling::Mode::CTO_WARNING && (!G->config.implicit_post_checktextureoverride_used || Profiling::cto_warning.empty()))
		Profiling::mode = (Profiling::Mode)((int)Profiling::mode + 1);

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


// Start with a fresh set of shaders in the scene - either called explicitly via keypress, or after no hunting for 1 minute (see comment in RunFrameActions) Caller must have taken G->locks.mCriticalSection (if enabled)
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
	G->hunting_d3d11.mSelectedRenderTarget = ((ID3D11Resource *)-1);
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

void ParseHuntingSection()
{
	intptr_t i;
	wchar_t buf[MAX_PATH];
	int repeat = 8, noRepeat = 0;
	MarkingMode new_marking_mode;
	static MarkingMode prev_marking_mode = MarkingMode::INVALID;

	LogInfo("[Hunting]\n");
	G->hunting.hunting = GetIniInt(L"Hunting", L"hunting", 0, nullptr);

	// Number of frames a IB/VB buffer hash can remain in the overlay tracking cache without being encountered again before it is purged.
	// If >= 0, stale hashes are removed by PurgeStaleVisitedBufferHashes() once per frame at the start of D3D11SwapChain::Present().
	G->hunting.overlay_buffer_hash_lifetime = GetIniInt(L"Hunting", L"overlay_buffer_hash_lifetime", -1, nullptr);
	if (G->resources.track_region_hashes && G->hunting.overlay_buffer_hash_lifetime < 0)
		G->hunting.overlay_buffer_hash_lifetime = 0;

	// reload_config is registered even if not hunting - this allows us to turn on hunting in the ini dynamically without having to relaunch the game. This can be useful in games that receive a significant performance hit with hunting on, or where a broken effect is discovered while playing normally where it may not be easy/fast to find the effect again later.
	G->config.config_reloadable = RegisterIniKeyBinding(L"Hunting", L"reload_config", FlagConfigReload, nullptr, noRepeat, nullptr);
	G->config.config_reloadable = RegisterIniKeyBinding(L"Hunting", L"wipe_user_config", FlagConfigReload, nullptr, noRepeat, (void*)true);

	// We're interested in performance measurements even in release mode
	// (possibly even especially in release mode), particularly if we want a user to send us a screenshot of the profiling info:
	RegisterIniKeyBinding(L"Hunting", L"monitor_performance", AnalysePerf, nullptr, noRepeat, nullptr);
	RegisterIniKeyBinding(L"Hunting", L"freeze_performance_monitor", FreezePerf, nullptr, noRepeat, nullptr);
	Profiling::interval = (INT64)(GetIniFloat(L"Hunting", L"monitor_performance_interval", 1.0f, nullptr) * 1000000);

	// Don't register hunting keys when hard disabled. In this case the only way to turn hunting on is to edit the ini file and reload it.
	if (G->hunting.hunting == HUNTING_MODE_DISABLED) {
		// There are glitches related to ShaderRegex processing for reloaded inis and shader compilation with `hunting = 0` So we better make sure that hunting mode won't actually be ever fully disabled
		G->hunting.hunting = HUNTING_MODE_SOFT_DISABLED;
		return;
	}

	// Let's also allow an easy toggle of hunting itself, for speed and playability.
	RegisterIniKeyBinding(L"Hunting", L"toggle_hunting", xxmi::hunting::ToggleHunting, nullptr, noRepeat, nullptr);

	repeat = GetIniInt(L"Hunting", L"repeat_rate", repeat, nullptr);

	// For a better user experience we avoid resetting the marking mode on config reload if the next_marking_mode key is enabled, unless marking_mode was actually changed since the last config reload:
	new_marking_mode = GetIniEnumClass(L"Hunting", L"marking_mode", MarkingMode::INVALID, nullptr, MarkingModeNames);
	if (new_marking_mode != prev_marking_mode)
		G->hunting.marking_mode = prev_marking_mode = new_marking_mode;
	RegisterIniKeyBinding(L"Hunting", L"next_marking_mode", xxmi::hunting::NextMarkingMode, nullptr, noRepeat, nullptr);

	if (GetIniStringAndLog(L"Hunting", L"marking_actions", 0, buf, MAX_PATH)) {
		G->hunting.marking_actions = parse_enum_option_string<const wchar_t *, MarkingAction>
			(MarkingActionNames, buf, nullptr);
	} else
		G->hunting.marking_actions = MarkingAction::DEFAULT;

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

	G->runtime.ENABLE_TUNE = GetIniBool(L"Hunting", L"tune_enable", false, nullptr);
	G->runtime.gTuneStep = GetIniFloat(L"Hunting", L"tune_step", 1.0f, nullptr);

	for (i = 0; i < 4; i++) {
		_snwprintf(buf, 16, L"tune%Ii_up", i + 1);
		RegisterIniKeyBinding(L"Hunting", buf, xxmi::hunting::TuneUp, nullptr, repeat, (void*)i);

		_snwprintf(buf, 16, L"tune%Ii_down", i + 1);
		RegisterIniKeyBinding(L"Hunting", buf, xxmi::hunting::TuneDown, nullptr, repeat, (void*)i);
	}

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

void PurgeStaleVisitedBufferHashes(xxmi::d3d11::D3D11Device* device)
{
	EnterCriticalSectionPretty(&G->locks.mCriticalSection);
	xxmi::hunting::PurgeStaleVisitedBuffers(G->hunting, G->timing.frame_no);
	LeaveCriticalSection(&G->locks.mCriticalSection);
}
