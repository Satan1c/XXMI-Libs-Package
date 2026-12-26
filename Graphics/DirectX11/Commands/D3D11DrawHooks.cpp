#include <d3d11_3.h>

#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Core/Hunting/HuntingActions.h"
#include "Core/Logging/log.h"
#include "Graphics/DirectX11/globals.h"
#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"

namespace {

// The "this" slot of a command list run owns one reference (see ResourceCopyTarget::SetResource).
// The game's argument buffer gets one for the call, and whatever the slot holds after the run is released,
// which is a replacement when a script set "this".
class IndirectArgsReference {
public:
	explicit IndirectArgsReference(ID3D11Buffer *&buffer) :
		buffer(buffer)
	{
		if (buffer)
			buffer->AddRef();
	}

	~IndirectArgsReference()
	{
		if (buffer)
			buffer->Release();
	}

	IndirectArgsReference(const IndirectArgsReference &) = delete;
	IndirectArgsReference &operator=(const IndirectArgsReference &) = delete;

private:
	ID3D11Buffer *&buffer;
};

}

void xxmi::d3d11::D3D11Context::DeferInputLayoutOverride(xxmi::d3d11::D3D11InputLayout* pInputLayout)
{
	LogDebug("D3D11Context::DeferInputLayoutOverride(%s@%p) called pInputLayout=%p\n", type_name(this), this, pInputLayout);

	if (mOverrideInputLayout != nullptr)
		mOverrideInputLayout->Release();

	mOverrideInputLayout = pInputLayout;
}

void xxmi::d3d11::D3D11Context::OverrideInputLayout()
{
	if (mOverrideInputLayout == nullptr || mOverrideInputLayout == mCurrentInputLayout)
		return;

	LogDebug("D3D11Context::OverrideInputLayout(%s@%p) called mOverrideInputLayout=%p\n", type_name(this), this, mOverrideInputLayout);

	if (mOriginalInputLayout == nullptr) {
		// Own the saved layout: IASetInputLayout releases the current wrapper,
		// so without an AddRef here the saved pointer can dangle before RestoreInputLayout runs if the game holds no reference of its own.
		mOriginalInputLayout = mCurrentInputLayout;
		if (mOriginalInputLayout)
			mOriginalInputLayout->AddRef();
	}
	mInputLayoutOverridden = true;

	IASetInputLayout(mOverrideInputLayout);
}

void xxmi::d3d11::D3D11Context::RestoreInputLayout()
{
	LogDebug("D3D11Context::RestoreInputLayout(%s@%p) called mOriginalInputLayout=%p\n", type_name(this), this, mOriginalInputLayout);

	mOverrideInputLayout->Release();

	IASetInputLayout(mOriginalInputLayout);

	if (mOriginalInputLayout)
		mOriginalInputLayout->Release();

	mOverrideInputLayout = nullptr;
	mOriginalInputLayout = nullptr;
	mInputLayoutOverridden = false;
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IASetInputLayout(THIS_
	/* [annotation] */
	__in_opt ID3D11InputLayout *pInputLayout)
{
	LogDebug("D3D11Context::IASetInputLayout(%s@%p) called pInputLayout=%p\n", type_name(this), this, pInputLayout);

	if (mCurrentInputLayout)
		mCurrentInputLayout->Release();

	mCurrentInputLayout = pInputLayout ? static_cast<xxmi::d3d11::D3D11InputLayout*>(pInputLayout) : nullptr;

	if (mCurrentInputLayout)
		mCurrentInputLayout->AddRef();

	ID3D11InputLayout *orig_layout = mCurrentInputLayout ? mCurrentInputLayout->GetOrigInputLayout() : nullptr;
	_orig->IASetInputLayout(orig_layout);
	mTracker.RecordInputLayout(orig_layout);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::IAGetInputLayout(THIS_
	/* [annotation] */
	__out  ID3D11InputLayout **ppInputLayout)
{
	if (!ppInputLayout)
		return;

	*ppInputLayout = mCurrentInputLayout;

	if (mCurrentInputLayout)
		mCurrentInputLayout->AddRef();
}

// Register currently set index and vertex buffers for browsing in Shader Hunting Mode overlay.
void xxmi::d3d11::D3D11Context::RegisterHuntedBuffers(DrawContext &data)
{
	// Register Index Buffer hash.
	if (G->hunting.mSelectedIndexBuffer != 0 && G->hunting.mSelectedIndexBuffer != UINT32_MAX || G->hunting.mSelectedIndexBufferPos == INT_MAX) {
		const IndexBufferBinding& b = mCurrentIndexBufferBinding;

		if (b.buffer && b.offset) {
			const UINT region_offset = GetIndexBufferRegionOffset(b.format, &data.call_info, b.offset);
			const UINT region_size = GetIndexBufferRegionSize(b.format, &data.call_info);

			mCurrentIndexBuffer = GetRegionHash(this, b.buffer, region_offset, region_size);
			RegisterVisitedIndexBuffer(mCurrentIndexBuffer);
		}
	}

	// Update Vertex Buffers hashes.
	if (G->hunting.mSelectedVertexBuffer != 0 && G->hunting.mSelectedVertexBuffer != UINT32_MAX || G->hunting.mSelectedVertexBufferPos == INT_MAX) {
		UINT start_pos = 0, end_pos = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;

		if (G->hunting.gSelectedVertexBufferSlotId >= 0) {
			start_pos = G->hunting.gSelectedVertexBufferSlotId;
			end_pos = G->hunting.gSelectedVertexBufferSlotId + 1;
		}

		for (UINT i = start_pos; i < end_pos; i++) {
			const VertexBufferBinding& b = mCurrentVertexBuffersBindings[i];

			if (b.buffer && b.stride) {
				const UINT region_offset = GetVertexBufferRegionOffset(b.stride, &data.call_info, b.offset);
				const UINT region_size = GetVertexBufferRegionSize(b.stride, &data.call_info);

				mCurrentVertexBuffers[i] = GetRegionHash(this, b.buffer, region_offset, region_size);
			}
		}

		// Register Vertex Buffers hashes under the same lock.
		EnterCriticalSectionPretty(&G->locks.mCriticalSection);

		for (UINT i = 0; i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT; i++) {
			xxmi::hunting::RegisterVisitedVertexBufferNoLock(G->hunting, G->timing.frame_no, mCurrentVertexBuffers[i], i);
		}

		LeaveCriticalSection(&G->locks.mCriticalSection);
	}
}

// Records the visited slots of the selected vertex buffer.
// Returns true when this draw uses a selected buffer, shader or render target.
// Caller holds the critical section.
bool xxmi::d3d11::D3D11Context::IsSelectedDraw(DrawContext &data)
{
	UINT selectedVertexBufferPos = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
	UINT selectedRenderTargetPos;
	UINT i;

	if (G->hunting.mSelectedVertexBuffer != 0 && G->hunting.mSelectedVertexBuffer != UINT32_MAX) {
		for (i = 0; i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT; ++i) {
			if (mCurrentVertexBuffers[i] == G->hunting.mSelectedVertexBuffer) {
				G->hunting.gVisitedVertexBufferSlotIds.insert(i);

				if (G->hunting.gSelectedVertexBufferSlotId == -1 || i == G->hunting.gSelectedVertexBufferSlotId) {
					G->hunting_d3d11.gSelectedVertexBufferDrawInfo = data.call_info;
					selectedVertexBufferPos = i;
				}
			}
		}
	}

	for (selectedRenderTargetPos = 0; selectedRenderTargetPos < mCurrentRenderTargets.size(); ++selectedRenderTargetPos) {
		if (mCurrentRenderTargets[selectedRenderTargetPos] == G->hunting_d3d11.mSelectedRenderTarget)
			break;
	}

	return mCurrentIndexBuffer == G->hunting.mSelectedIndexBuffer ||
		mCurrentVertexShader == G->hunting.mSelectedVertexShader ||
		mCurrentPixelShader == G->hunting.mSelectedPixelShader ||
		mCurrentGeometryShader == G->hunting.mSelectedGeometryShader ||
		mCurrentDomainShader == G->hunting.mSelectedDomainShader ||
		mCurrentHullShader == G->hunting.mSelectedHullShader ||
		selectedVertexBufferPos < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT ||
		selectedRenderTargetPos < mCurrentRenderTargets.size();
}

// SwitchPSShader hands the bound class instances on to the shader it binds,
// and the pink shader has no interfaces to take them.
bool xxmi::d3d11::D3D11Context::CanMarkPink()
{
	return mDevice->mPinkingShader && !mTracker.HasClassInstances(Stage::PS);
}

// Caller holds the critical section.
void xxmi::d3d11::D3D11Context::SnapshotSelectedDraw(DrawContext &data)
{
	UINT i;

	LogDebug("  Skipping selected operation. CurrentIndexBuffer = %08lx, CurrentVertexShader = %016I64x, CurrentPixelShader = %016I64x\n",
		mCurrentIndexBuffer, mCurrentVertexShader, mCurrentPixelShader);

	// Snapshot render target list.
	if (G->hunting_d3d11.mSelectedRenderTargetSnapshot != G->hunting_d3d11.mSelectedRenderTarget)
	{
		G->hunting_d3d11.mSelectedRenderTargetSnapshotList.clear();
		G->hunting_d3d11.mSelectedRenderTargetSnapshot = G->hunting_d3d11.mSelectedRenderTarget;
	}
	G->hunting_d3d11.mSelectedRenderTargetSnapshotList.insert(mCurrentRenderTargets.begin(), mCurrentRenderTargets.end());
	// Snapshot info.
	if (G->hunting.mSelectedVertexBuffer != 0 && G->hunting.mSelectedVertexBuffer != UINT32_MAX) {
		UINT start_pos = 0, end_pos = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
		if (G->hunting.gSelectedVertexBufferSlotId >= 0) {
			start_pos = G->hunting.gSelectedVertexBufferSlotId;
			end_pos = G->hunting.gSelectedVertexBufferSlotId + 1;
		}
		for (i = start_pos; i < end_pos; i++) {
			if (mCurrentVertexBuffers[i] == G->hunting.mSelectedVertexBuffer) {
				G->hunting.mSelectedVertexBuffer_VertexShader.insert(mCurrentVertexShader);
				G->hunting.mSelectedVertexBuffer_PixelShader.insert(mCurrentPixelShader);
			}
		}
	}
	if (G->hunting.mSelectedIndexBuffer != 0 && G->hunting.mSelectedIndexBuffer != UINT32_MAX) {
		if (mCurrentIndexBuffer == G->hunting.mSelectedIndexBuffer) {
			G->hunting_d3d11.gSelectedIndexBufferDrawInfo = data.call_info;
			G->hunting.mSelectedIndexBuffer_VertexShader.insert(mCurrentVertexShader);
			G->hunting.mSelectedIndexBuffer_PixelShader.insert(mCurrentPixelShader);
		}
	}
	if (mCurrentVertexShader == G->hunting.mSelectedVertexShader) {
		for (i = 0; i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT; i++) {
			if (mCurrentVertexBuffers[i])
				G->hunting.mSelectedVertexShader_VertexBuffer.insert(mCurrentVertexBuffers[i]);
		}
		if (mCurrentIndexBuffer)
			G->hunting.mSelectedVertexShader_IndexBuffer.insert(mCurrentIndexBuffer);
	}
	if (mCurrentPixelShader == G->hunting.mSelectedPixelShader) {
		for (i = 0; i < D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT; i++) {
			if (mCurrentVertexBuffers[i])
				G->hunting.mSelectedVertexShader_VertexBuffer.insert(mCurrentVertexBuffers[i]);
		}
		if (mCurrentIndexBuffer)
			G->hunting.mSelectedPixelShader_IndexBuffer.insert(mCurrentIndexBuffer);
	}
	if (G->hunting.marking_mode == MarkingMode::SKIP || (G->hunting.marking_mode == MarkingMode::PINK && !CanMarkPink()))
	{
		data.call_info.skip = true;

		// If we have transferred the draw call to a custom shader via "handling = skip" and "draw = from_caller" we still want a way to skip it for hunting.
		// We can't reuse call_info.skip for that, as that is also set by "handling=skip",
		// which may happen before the "draw=from_caller",
		// so we use a second skip flag specifically for hunting:
		data.call_info.hunting_skip = true;
	}
	else if (G->hunting.marking_mode == MarkingMode::PINK)
	{
		data.oldPixelShader = SwitchPSShader(mDevice->mPinkingShader);
		data.marked_pink = true;
	}
}

void xxmi::d3d11::D3D11Context::HuntBeforeDraw(DrawContext &data)
{
	// Register currently set index and vertex buffers for browsing in Shader Hunting Mode overlay.
	if (G->resources.track_region_hashes)
		RegisterHuntedBuffers(data);

	// In some cases stat collection can have a significant performance impact or may result in a runaway memory leak,
	// so only do it if dump_usage is enabled.
	if (G->shaders.DumpUsage)
		RecordGraphicsShaderStats();

	EnterCriticalSectionPretty(&G->locks.mCriticalSection);

	if (IsSelectedDraw(data))
		SnapshotSelectedDraw(data);

	LeaveCriticalSection(&G->locks.mCriticalSection);
}

void xxmi::d3d11::D3D11Context::RunShaderOverrides(DrawContext &data)
{
	ShaderOverride *shader_override;

	// One flush for the binds of all the runs below, before the draw:
	const PendingBindsHold hold(this);

	// Fetched right before each run, not up front:
	// a run may reload the ini and leave earlier pointers dangling.
	shader_override = GetBoundShaderOverride(mVertexShaderOverride, mCurrentVertexShader);

	if (shader_override) {
		data.post_commands[0] = &shader_override->post_command_list;
		ProcessShaderOverride(shader_override, false, &data);
	}

	if (mCurrentHullShader) {
		shader_override = GetBoundShaderOverride(mHullShaderOverride, mCurrentHullShader);

		if (shader_override) {
			data.post_commands[1] = &shader_override->post_command_list;
			ProcessShaderOverride(shader_override, false, &data);
		}
	}

	if (mCurrentDomainShader) {
		shader_override = GetBoundShaderOverride(mDomainShaderOverride, mCurrentDomainShader);

		if (shader_override) {
			data.post_commands[2] = &shader_override->post_command_list;
			ProcessShaderOverride(shader_override, false, &data);
		}
	}

	if (mCurrentGeometryShader) {
		shader_override = GetBoundShaderOverride(mGeometryShaderOverride, mCurrentGeometryShader);

		if (shader_override) {
			data.post_commands[3] = &shader_override->post_command_list;
			ProcessShaderOverride(shader_override, false, &data);
		}
	}

	shader_override = GetBoundShaderOverride(mPixelShaderOverride, mCurrentPixelShader);

	if (shader_override) {
		data.post_commands[4] = &shader_override->post_command_list;
		ProcessShaderOverride(shader_override, true, &data);
	}

	OverrideInputLayout();
}

void xxmi::d3d11::D3D11Context::BeforeDraw(DrawContext &data)
{
	draw_number++;

	Profiling::State profiling_state;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	// Register index buffer if it wasn't explicitly set in current indexed draw call.
	// Required for CheckTextureOverride to work for indexed draw calls that are re-using previously set IB.
	if (G->resources.track_implicit_index_buffers)
	{
		IndexBufferBinding& b = mCurrentIndexBufferBinding;

		if (!b.is_explicit && b.buffer && data.call_info.IndexCount) {
			_orig->IASetIndexBuffer(b.buffer, b.format, b.offset);
			mTracker.RecordIndexBuffer(b.buffer, b.format, b.offset);
		}

		b.is_explicit = false;
	}

	// Before marking, which saves the bound shader and puts it back after the draw:
	// swapped in later, a replacement would cover the pink shader and be lost again in AfterDraw.
	if (G->hunting.fix_enabled)
		DeferredShaderReplacementBeforeDraw();

	// If we are not hunting shaders, we should skip all of this shader management for a performance bump.
	if (G->hunting.hunting == HUNTING_MODE_ENABLED)
		HuntBeforeDraw(data);

	if (!G->hunting.fix_enabled)
		goto out_profile;

	// Override settings?
	if (!G->shaders_d3d11.mShaderOverrideMap.empty())
		RunShaderOverrides(data);

out_profile:
	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::draw_overhead);
}

void xxmi::d3d11::D3D11Context::AfterDraw(DrawContext &data)
{
	int i;
	Profiling::State profiling_state;

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::start(&profiling_state);

	if (data.call_info.skip)
		Profiling::skipped_draw_calls++;

	InvalidateDrawWrites();

	for (i = 0; i < 5; i++) {
		if (data.post_commands[i]) {
			RunCommandListInScope(mDevice, this, data.post_commands[i], &data.call_info, true);
		}
	}

	if (data.oldVertexShader) {
		ID3D11VertexShader *ret;
		ret = SwitchVSShader(data.oldVertexShader);
		data.oldVertexShader->Release();
		if (ret)
			ret->Release();
	}
	if (data.oldPixelShader || data.marked_pink) {
		ID3D11PixelShader *ret;
		ret = SwitchPSShader(data.oldPixelShader);
		if (data.oldPixelShader)
			data.oldPixelShader->Release();
		if (ret)
			ret->Release();
	}

	if (mInputLayoutOverridden) {
		RestoreInputLayout();
	}

	if (Profiling::mode == Profiling::Mode::SUMMARY)
		Profiling::end(&profiling_state, &Profiling::draw_overhead);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawIndexed(THIS_
	/* [annotation] */
	__in  UINT IndexCount,
	/* [annotation] */
	__in  UINT StartIndexLocation,
	/* [annotation] */
	__in  INT BaseVertexLocation)
{
	DrawContext c = DrawContext(DrawCall::DrawIndexed, 0, IndexCount, 0, BaseVertexLocation, StartIndexLocation, 0, nullptr, 0);
	BeforeDraw(c);

	if (!c.call_info.skip)
		 _orig->DrawIndexed(IndexCount, StartIndexLocation, BaseVertexLocation);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::Draw(THIS_
	/* [annotation] */
	__in  UINT VertexCount,
	/* [annotation] */
	__in  UINT StartVertexLocation)
{
	DrawContext c = DrawContext(DrawCall::Draw, VertexCount, 0, 0, StartVertexLocation, 0, 0, nullptr, 0);
	BeforeDraw(c);

	if (!c.call_info.skip)
		 _orig->Draw(VertexCount, StartVertexLocation);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawIndexedInstanced(THIS_
	/* [annotation] */
	__in  UINT IndexCountPerInstance,
	/* [annotation] */
	__in  UINT InstanceCount,
	/* [annotation] */
	__in  UINT StartIndexLocation,
	/* [annotation] */
	__in  INT BaseVertexLocation,
	/* [annotation] */
	__in  UINT StartInstanceLocation)
{
	DrawContext c = DrawContext(DrawCall::DrawIndexedInstanced, 0, IndexCountPerInstance, InstanceCount, BaseVertexLocation, StartIndexLocation, StartInstanceLocation, nullptr, 0);
	BeforeDraw(c);

	if (!c.call_info.skip)
		_orig->DrawIndexedInstanced(IndexCountPerInstance, InstanceCount, StartIndexLocation,
		BaseVertexLocation, StartInstanceLocation);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawInstanced(THIS_
	/* [annotation] */
	__in  UINT VertexCountPerInstance,
	/* [annotation] */
	__in  UINT InstanceCount,
	/* [annotation] */
	__in  UINT StartVertexLocation,
	/* [annotation] */
	__in  UINT StartInstanceLocation)
{
	DrawContext c = DrawContext(DrawCall::DrawInstanced, VertexCountPerInstance, 0, InstanceCount, StartVertexLocation, 0, StartInstanceLocation, nullptr, 0);
	BeforeDraw(c);

	if (!c.call_info.skip)
		_orig->DrawInstanced(VertexCountPerInstance, InstanceCount, StartVertexLocation, StartInstanceLocation);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawAuto(THIS)
{
	DrawContext c = DrawContext(DrawCall::DrawAuto, 0, 0, 0, 0, 0, 0, nullptr, 0);
	BeforeDraw(c);

	if (!c.call_info.skip)
		_orig->DrawAuto();
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawIndexedInstancedIndirect(THIS_
	/* [annotation] */
	__in  ID3D11Buffer *pBufferForArgs,
	/* [annotation] */
	__in  UINT AlignedByteOffsetForArgs)
{
	const IndirectArgsReference args_reference(pBufferForArgs);
	DrawContext c = DrawContext(DrawCall::DrawIndexedInstancedIndirect, 0, 0, 0, 0, 0, 0, &pBufferForArgs, AlignedByteOffsetForArgs);
	BeforeDraw(c);

	if (!c.call_info.skip)
		_orig->DrawIndexedInstancedIndirect(pBufferForArgs, AlignedByteOffsetForArgs);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DrawInstancedIndirect(THIS_
	/* [annotation] */
	__in  ID3D11Buffer *pBufferForArgs,
	/* [annotation] */
	__in  UINT AlignedByteOffsetForArgs)
{
	const IndirectArgsReference args_reference(pBufferForArgs);
	DrawContext c = DrawContext(DrawCall::DrawInstancedIndirect, 0, 0, 0, 0, 0, 0, &pBufferForArgs, AlignedByteOffsetForArgs);
	BeforeDraw(c);

	if (!c.call_info.skip)
		_orig->DrawInstancedIndirect(pBufferForArgs, AlignedByteOffsetForArgs);
	AfterDraw(c);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ClearRenderTargetView(THIS_
	/* [annotation] */
	__in  ID3D11RenderTargetView *pRenderTargetView,
	/* [annotation] */
	__in  const FLOAT ColorRGBA[4])
{
	xxmi::PreSkips pre_skips;

	RunViewCommandList(mDevice, this, &G->runtime_d3d11.clear_rtv_command_list, pRenderTargetView, false, pre_skips);
	_orig->ClearRenderTargetView(pRenderTargetView, ColorRGBA);
	InvalidateViewWrites(pRenderTargetView);
	RunViewCommandList(mDevice, this, &G->runtime_d3d11.post_clear_rtv_command_list, pRenderTargetView, true, pre_skips);
}

bool xxmi::d3d11::D3D11Context::BeforeDispatch(DispatchContext *context)
{
	dispatch_number++;

	if (G->hunting.hunting == HUNTING_MODE_ENABLED) {
		if (G->shaders.DumpUsage)
			RecordComputeShaderStats();

		if (mCurrentComputeShader == G->hunting.mSelectedComputeShader) {
			// A dispatch has no pixel shader to replace with the pink one, so pink skips it as well.
			if (G->hunting.marking_mode == MarkingMode::SKIP || G->hunting.marking_mode == MarkingMode::PINK)
				return false;
		}
	}

	if (!G->hunting.fix_enabled)
		return true;

	DeferredShaderReplacementBeforeDispatch();

	// Override settings?
	if (!G->shaders_d3d11.mShaderOverrideMap.empty()) {
		ShaderOverride *shader_override = GetBoundShaderOverride(mComputeShaderOverride, mCurrentComputeShader);
		if (shader_override) {
			context->post_commands = &shader_override->post_command_list;
			// XXX: Not using ProcessShaderOverride() as a
			// lot of it's logic doesn't really apply to compute shaders.
			// The main thing we care about is the command list, so just run that:
			RunCommandListInScope(mDevice, this, &shader_override->command_list, &context->call_info, false);
			return !context->call_info.skip;
		}
	}

	return true;
}

void xxmi::d3d11::D3D11Context::AfterDispatch(DispatchContext *context)
{
	InvalidateDispatchWrites();

	if (context->post_commands)
		RunCommandListInScope(mDevice, this, context->post_commands, &context->call_info, true);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::Dispatch(THIS_
	/* [annotation] */
	__in  UINT ThreadGroupCountX,
	/* [annotation] */
	__in  UINT ThreadGroupCountY,
	/* [annotation] */
	__in  UINT ThreadGroupCountZ)
{
	DispatchContext context{ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ};

	if (BeforeDispatch(&context))
		_orig->Dispatch(ThreadGroupCountX, ThreadGroupCountY, ThreadGroupCountZ);
	else
		Profiling::skipped_draw_calls++;

	AfterDispatch(&context);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::DispatchIndirect(THIS_
	/* [annotation] */
	__in  ID3D11Buffer *pBufferForArgs,
	/* [annotation] */
	__in  UINT AlignedByteOffsetForArgs)
{
	const IndirectArgsReference args_reference(pBufferForArgs);
	DispatchContext context{&pBufferForArgs, AlignedByteOffsetForArgs};

	if (BeforeDispatch(&context))
		_orig->DispatchIndirect(pBufferForArgs, AlignedByteOffsetForArgs);
	else
		Profiling::skipped_draw_calls++;

	AfterDispatch(&context);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ClearUnorderedAccessViewUint(THIS_
	/* [annotation] */
	__in  ID3D11UnorderedAccessView *pUnorderedAccessView,
	/* [annotation] */
	__in  const UINT Values[4])
{
	xxmi::PreSkips pre_skips;

	RunViewCommandList(mDevice, this, &G->runtime_d3d11.clear_uav_uint_command_list, pUnorderedAccessView, false, pre_skips);
	_orig->ClearUnorderedAccessViewUint(pUnorderedAccessView, Values);
	InvalidateViewWrites(pUnorderedAccessView);
	RunViewCommandList(mDevice, this, &G->runtime_d3d11.post_clear_uav_uint_command_list, pUnorderedAccessView, true, pre_skips);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ClearUnorderedAccessViewFloat(THIS_
	/* [annotation] */
	__in  ID3D11UnorderedAccessView *pUnorderedAccessView,
	/* [annotation] */
	__in  const FLOAT Values[4])
{
	xxmi::PreSkips pre_skips;

	RunViewCommandList(mDevice, this, &G->runtime_d3d11.clear_uav_float_command_list, pUnorderedAccessView, false, pre_skips);
	_orig->ClearUnorderedAccessViewFloat(pUnorderedAccessView, Values);
	InvalidateViewWrites(pUnorderedAccessView);
	RunViewCommandList(mDevice, this, &G->runtime_d3d11.post_clear_uav_float_command_list, pUnorderedAccessView, true, pre_skips);
}

STDMETHODIMP_(void) xxmi::d3d11::D3D11Context::ClearDepthStencilView(THIS_
	/* [annotation] */
	__in  ID3D11DepthStencilView *pDepthStencilView,
	/* [annotation] */
	__in  UINT ClearFlags,
	/* [annotation] */
	__in  FLOAT Depth,
	/* [annotation] */
	__in  UINT8 Stencil)
{
	xxmi::PreSkips pre_skips;

	RunViewCommandList(mDevice, this, &G->runtime_d3d11.clear_dsv_command_list, pDepthStencilView, false, pre_skips);
	_orig->ClearDepthStencilView(pDepthStencilView, ClearFlags, Depth, Stencil);
	RunViewCommandList(mDevice, this, &G->runtime_d3d11.post_clear_dsv_command_list, pDepthStencilView, true, pre_skips);
}
