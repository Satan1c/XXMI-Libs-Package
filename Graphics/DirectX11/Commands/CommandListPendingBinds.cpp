// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


#pragma region ResolvedResourceInvalidation

// Drops every resolve this run has made.
// Called by anything that binds:
// a resolve says what a slot held at the moment it was read,
// so after a bind a cached one would answer for the resource that was there before it.
void invalidate_resolved_resources(CommandListState *state)
{
	for (unsigned i = 0; i < state->resolved_count; i++)
		state->resolved_resources[i].Release();

	state->resolved_count = 0;
}

#pragma endregion ResolvedResourceInvalidation


#pragma region PendingBindsFlush


void FlushPendingBinds(xxmi::d3d11::D3D11Context *context)
{
	if (context->mPendingBinds.Empty())
		return;

	context->mPendingBinds.Flush(context->mTracker, SetShaderResourcesBatch, SetConstantBuffersBatch, SetConstantBufferRegionsBatch);
}

PendingBindsHold::PendingBindsHold(xxmi::d3d11::D3D11Context *context) :
	context(context)
{
	context->mPendingBinds.Hold();
}

// Released before the flush, so that nothing the flush does can find it held.
PendingBindsHold::~PendingBindsHold()
{
	context->mPendingBinds.Unhold();
	FlushPendingBinds(context);
}

// Makes the shader resource and constant buffer binds this run has recorded but not yet sent.
// Called before anything that reads or writes a t or cb slot of the real pipeline,
// and drops the resolves like any other bind does:
// D3D11 unbinds the view of a resource that is also bound as an output.
void FlushD3D11ScriptSlots(CommandListState *state)
{
	if (state->mContext->mPendingBinds.Empty())
		return;

	FlushPendingBinds(state->mContext);
	invalidate_resolved_resources(state);
}

#pragma endregion PendingBindsFlush


#pragma region PipelineStageCalls

// D3D11 splits most of the pipeline per shader stage,
// as six near-identical methods where one with a stage argument would have done.
// The t, u and cb slot reads and binds go through the wrappers below,
// so that a stage is spelled out once instead of in each caller:
// a single slot passes a count of 1,
// and the slot range batches pass the whole range, hence the names.
//
// A stage with no slots of that kind is rejected at parse time,
// so reaching one here is a bug and is reported as such.

static void LogUnknownShaderType(wchar_t shader_type)
{
	LogOverlay(LOG_DIRE, "BUG: Unknown shader type: \"%C\"\n", shader_type);
}

void GetConstantBuffersBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer **buffers, UINT *cb_offsets, UINT *cb_sizes)
{
	Stage stage;
	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	tracker.ConstantBuffers(stage, first, count, buffers, cb_offsets, cb_sizes);
	add_ref_slots(buffers, count);
}

void SetConstantBuffersBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer *const *buffers)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetConstantBuffers(first, count, buffers); break;
		case Stage::HS: context->HSSetConstantBuffers(first, count, buffers); break;
		case Stage::DS: context->DSSetConstantBuffers(first, count, buffers); break;
		case Stage::GS: context->GSSetConstantBuffers(first, count, buffers); break;
		case Stage::PS: context->PSSetConstantBuffers(first, count, buffers); break;
		case Stage::CS: context->CSSetConstantBuffers(first, count, buffers); break;
	}
	tracker.RecordConstantBuffers(stage, first, count, buffers, nullptr, nullptr);

	Profiling::constant_buffer_bind_calls++;
	Profiling::constant_buffer_slots_bound += count;
}

// Binds a window of each buffer rather than all of it, in constants of 16 bytes.
// A driver may refuse to support constant buffer offsetting,
// so this is only used where a region was actually asked for.
void SetConstantBufferRegionsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11Buffer *const *buffers, const UINT *cb_first, const UINT *cb_counts)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::HS: context->HSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::DS: context->DSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::GS: context->GSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::PS: context->PSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
		case Stage::CS: context->CSSetConstantBuffers1(first, count, buffers, cb_first, cb_counts); break;
	}
	tracker.RecordConstantBuffers(stage, first, count, buffers, cb_first, cb_counts);

	Profiling::constant_buffer_bind_calls++;
	Profiling::constant_buffer_slots_bound += count;
}

void GetShaderResourcesBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11ShaderResourceView **views)
{
	Stage stage;
	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	tracker.ShaderResources(stage, first, count, views);
	add_ref_slots(views, count);
}

void SetShaderResourcesBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11ShaderResourceView *const *views)
{
	ID3D11DeviceContext1 *context = tracker.Context();
	Stage stage;

	if (!StageFromShaderType(shader_type, &stage)) {
		LogUnknownShaderType(shader_type);
		return;
	}

	switch (stage) {
		case Stage::VS: context->VSSetShaderResources(first, count, views); break;
		case Stage::HS: context->HSSetShaderResources(first, count, views); break;
		case Stage::DS: context->DSSetShaderResources(first, count, views); break;
		case Stage::GS: context->GSSetShaderResources(first, count, views); break;
		case Stage::PS: context->PSSetShaderResources(first, count, views); break;
		case Stage::CS: context->CSSetShaderResources(first, count, views); break;
	}
	tracker.RecordShaderResources(stage, first, count, views);

	Profiling::shader_resource_bind_calls++;
	Profiling::shader_resource_slots_bound += count;
}

// Only the pixel and compute stages have UAV slots,
// and the pixel ones are part of the output merger rather than of the stage,
// which is why they come and go with the render targets.
void GetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView **views)
{
	switch (shader_type) {
		case L'c':
			tracker.ComputeUavs(first, count, views);
			break;
		case L'p':
			tracker.OutputMergerUavs(first, count, views);
			break;
		default:
			LogUnknownShaderType(shader_type);
			return;
	}

	add_ref_slots(views, count);
}

void SetUnorderedAccessViewsBatch(D3D11StateTracker &tracker, wchar_t shader_type, UINT first, UINT count,
		ID3D11UnorderedAccessView *const *views, const UINT *initial_counts)
{
	ID3D11DeviceContext1 *context = tracker.Context();

	switch (shader_type) {
		case L'c':
			context->CSSetUnorderedAccessViews(first, count, views, initial_counts);
			tracker.RecordComputeUavs(first, count, views);
			break;
		case L'p':
			// XXX: UNTESTED CODE PATH, unlike the compute shader case above,
			// which is used in practice.
			//
			// Other UAV slots keep their bindings, but render targets do not:
			// with NumRTVs = KEEP, D3D11 still unbinds every render target in a slot >= UAVStartSlot,
			// along with anything sharing a subresource with these views
			// (render target, shader resource, stream output target).
			// Binding ps-u2 therefore drops o2 and above.
			context->OMSetRenderTargetsAndUnorderedAccessViews(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
				nullptr, nullptr, first, count, views, initial_counts);
			tracker.RecordRenderTargetsAndUavs(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL,
				nullptr, nullptr, first, count, views);
			break;
		default:
			LogUnknownShaderType(shader_type);
			break;
	}
}

#pragma endregion PipelineStageCalls
