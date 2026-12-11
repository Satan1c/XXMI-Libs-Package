#include "D3D11StateTracker.h"

#include <cassert>
#include <algorithm>

#include "../../Common/log.h"

namespace xxmi::d3d11 {

namespace {

constexpr UINT kWholeBufferConstants = D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT;
constexpr const char *kStageNames[kStageCount] = { "vs", "hs", "ds", "gs", "ps", "cs" };
constexpr int kNoStage = -1;

static_assert(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL == xxmi::kKeepBinding, "keep sentinel");
static_assert(D3D11_KEEP_UNORDERED_ACCESS_VIEWS == xxmi::kKeepBinding, "keep sentinel");

// The widest table a ranged read can ask for:
constexpr unsigned kMaxRange = kSrvSlots;

using GetShaderResourcesFn = void (__stdcall ID3D11DeviceContext::*)(UINT, UINT, ID3D11ShaderResourceView **);
using GetSamplersFn = void (__stdcall ID3D11DeviceContext::*)(UINT, UINT, ID3D11SamplerState **);
using GetConstantBuffersFn = void (__stdcall ID3D11DeviceContext1::*)(UINT, UINT, ID3D11Buffer **, UINT *, UINT *);

const GetShaderResourcesFn kGetShaderResources[kStageCount] = {
	&ID3D11DeviceContext::VSGetShaderResources, &ID3D11DeviceContext::HSGetShaderResources,
	&ID3D11DeviceContext::DSGetShaderResources, &ID3D11DeviceContext::GSGetShaderResources,
	&ID3D11DeviceContext::PSGetShaderResources, &ID3D11DeviceContext::CSGetShaderResources,
};

const GetSamplersFn kGetSamplers[kStageCount] = {
	&ID3D11DeviceContext::VSGetSamplers, &ID3D11DeviceContext::HSGetSamplers,
	&ID3D11DeviceContext::DSGetSamplers, &ID3D11DeviceContext::GSGetSamplers,
	&ID3D11DeviceContext::PSGetSamplers, &ID3D11DeviceContext::CSGetSamplers,
};

const GetConstantBuffersFn kGetConstantBuffers[kStageCount] = {
	&ID3D11DeviceContext1::VSGetConstantBuffers1, &ID3D11DeviceContext1::HSGetConstantBuffers1,
	&ID3D11DeviceContext1::DSGetConstantBuffers1, &ID3D11DeviceContext1::GSGetConstantBuffers1,
	&ID3D11DeviceContext1::PSGetConstantBuffers1, &ID3D11DeviceContext1::CSGetConstantBuffers1,
};

// Get calls hand out a reference that the context's own binding already covers,
// so it is dropped at once and the pointers stay raw:
template <typename T>
void ReleaseAll(T **items, UINT num)
{
	for (UINT i = 0; i < num; i++) {
		if (items[i])
			items[i]->Release();
	}
}

template <typename T>
bool AnyNonNull(T *const *items, UINT num)
{
	for (UINT i = 0; items && i < num; i++) {
		if (items[i])
			return true;
	}
	return false;
}

void ReportMismatch(const char *what, int stage, UINT slot)
{
	LogOverlay(LOG_DIRE, "BUG: state tracker mismatch: %s%s%s slot %u\n",
			stage == kNoStage ? "" : kStageNames[stage], stage == kNoStage ? "" : " ", what, slot);
	assert(false);
}

template <typename T, typename Fetch>
void Verify([[maybe_unused]] const char *what, [[maybe_unused]] int stage, [[maybe_unused]] const T &tracked, [[maybe_unused]] Fetch &&fetch)
{
	if constexpr (XXMI_STATE_TRACKER_VERIFY) {
		if (!(tracked == fetch()))
			ReportMismatch(what, stage, 0);
	}
}

template <typename T, typename Fetch>
void VerifyRange([[maybe_unused]] const char *what, [[maybe_unused]] int stage, [[maybe_unused]] UINT first, [[maybe_unused]] UINT num,
		[[maybe_unused]] const T *tracked, [[maybe_unused]] Fetch &&fetch)
{
	if constexpr (XXMI_STATE_TRACKER_VERIFY) {
		T real[kMaxRange];
		fetch(first, num, real);

		for (UINT i = 0; i < num; i++) {
			if (!(tracked[i] == real[i]))
				ReportMismatch(what, stage, first + i);
		}
	}
}

// The entries a Set call just wrote are known.
// A read of anything unknown asks the context for the whole range at once, and keeps what it says.
// fetch(first, num, out) fills out with what the context has bound, without owning it.
template <typename T, unsigned N, typename Fetch>
// Returns false with out untouched for a range D3D11 would reject, as a Get call leaves it.
template <typename T, unsigned N, typename Fetch>
bool ReadRange(xxmi::BoundSlots<T, N> &table, const char *what, int stage, UINT first, UINT num, T *out, Fetch &&fetch)
{
	if (!xxmi::RangeFits(first, num, N))
		return false;

	if (table.CopyIfKnown(first, num, out)) {
		VerifyRange(what, stage, first, num, out, fetch);
		return true;
	}

	fetch(first, num, out);
	table.SetRange(first, num, out);
	return true;
}

// A bind of an input that shares its resource with an output comes out unbound,
// which is not predicted: what is bound while an output may be, is read back to know:
template <typename T, unsigned N>
void MarkNonNullUnknown(xxmi::BoundSlots<T, N> &table, UINT first, UINT num, const T *items)
{
	for (UINT i = 0; items && i < num; i++) {
		if (items[i])
			table.MarkUnknown(first + i, 1);
	}
}

template <class Shader>
ShaderBinding FetchShaderOf(ID3D11DeviceContext1 *context,
		void (__stdcall ID3D11DeviceContext::*get)(Shader **, ID3D11ClassInstance **, UINT *))
{
	Shader *shader = nullptr;
	UINT num_instances = 0;
	(context->*get)(&shader, nullptr, &num_instances);

	ShaderBinding binding;
	binding.shader = shader;
	binding.has_class_instances = num_instances != 0;

	if (shader)
		shader->Release();
	return binding;
}

ShaderBinding FetchShader(ID3D11DeviceContext1 *context, Stage stage)
{
	switch (stage) {
		case Stage::VS: return FetchShaderOf<ID3D11VertexShader>(context, &ID3D11DeviceContext::VSGetShader);
		case Stage::HS: return FetchShaderOf<ID3D11HullShader>(context, &ID3D11DeviceContext::HSGetShader);
		case Stage::DS: return FetchShaderOf<ID3D11DomainShader>(context, &ID3D11DeviceContext::DSGetShader);
		case Stage::GS: return FetchShaderOf<ID3D11GeometryShader>(context, &ID3D11DeviceContext::GSGetShader);
		case Stage::PS: return FetchShaderOf<ID3D11PixelShader>(context, &ID3D11DeviceContext::PSGetShader);
		case Stage::CS: return FetchShaderOf<ID3D11ComputeShader>(context, &ID3D11DeviceContext::CSGetShader);
	}
	return ShaderBinding();
}

void FetchShaderResources(ID3D11DeviceContext1 *context, Stage stage, UINT first, UINT num, ID3D11ShaderResourceView **views)
{
	(context->*kGetShaderResources[(unsigned)stage])(first, num, views);
	ReleaseAll(views, num);
}

void FetchSamplers(ID3D11DeviceContext1 *context, Stage stage, UINT first, UINT num, ID3D11SamplerState **samplers)
{
	(context->*kGetSamplers[(unsigned)stage])(first, num, samplers);
	ReleaseAll(samplers, num);
}

void FetchConstantBuffers(ID3D11DeviceContext1 *context, Stage stage, UINT first, UINT num, ConstantBufferBinding *out)
{
	ID3D11Buffer *buffers[kCbSlots];
	UINT windows_first[kCbSlots];
	UINT windows_num[kCbSlots];

	(context->*kGetConstantBuffers[(unsigned)stage])(first, num, buffers, windows_first, windows_num);
	ReleaseAll(buffers, num);

	for (UINT i = 0; i < num; i++) {
		out[i].buffer = buffers[i];
		out[i].first = windows_first[i];
		out[i].num = windows_num[i];
	}
}

void FetchVertexBuffers(ID3D11DeviceContext1 *context, UINT first, UINT num, VertexBufferBinding *out)
{
	ID3D11Buffer *buffers[kVbSlots];
	UINT strides[kVbSlots];
	UINT offsets[kVbSlots];

	context->IAGetVertexBuffers(first, num, buffers, strides, offsets);
	ReleaseAll(buffers, num);

	for (UINT i = 0; i < num; i++) {
		out[i].buffer = buffers[i];
		out[i].stride = strides[i];
		out[i].offset = offsets[i];
	}
}

IndexBufferBinding FetchIndexBuffer(ID3D11DeviceContext1 *context)
{
	IndexBufferBinding binding;
	context->IAGetIndexBuffer(&binding.buffer, &binding.format, &binding.offset);

	if (binding.buffer)
		binding.buffer->Release();
	return binding;
}

ID3D11InputLayout *FetchInputLayout(ID3D11DeviceContext1 *context)
{
	ID3D11InputLayout *layout = nullptr;
	context->IAGetInputLayout(&layout);

	if (layout)
		layout->Release();
	return layout;
}

D3D11_PRIMITIVE_TOPOLOGY FetchTopology(ID3D11DeviceContext1 *context)
{
	D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	context->IAGetPrimitiveTopology(&topology);
	return topology;
}

void FetchComputeUavs(ID3D11DeviceContext1 *context, UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	context->CSGetUnorderedAccessViews(first, num, uavs);
	ReleaseAll(uavs, num);
}

void FetchOutputMergerUavs(ID3D11DeviceContext1 *context, UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	context->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, first, num, uavs);
	ReleaseAll(uavs, num);
}

void FetchRenderTargets(ID3D11DeviceContext1 *context, UINT first, UINT num, ID3D11RenderTargetView **rtvs)
{
	// Asking for the first n views is all the API offers:
	ID3D11RenderTargetView *views[kRtvSlots];
	context->OMGetRenderTargets(first + num, views, nullptr);
	ReleaseAll(views, first + num);

	std::copy_n(views + first, num, rtvs);
}

ID3D11DepthStencilView *FetchDepthStencil(ID3D11DeviceContext1 *context)
{
	ID3D11DepthStencilView *dsv = nullptr;
	context->OMGetRenderTargets(0, nullptr, &dsv);

	if (dsv)
		dsv->Release();
	return dsv;
}

void FetchStreamOutputTargets(ID3D11DeviceContext1 *context, UINT first, UINT num, ID3D11Buffer **buffers)
{
	// Likewise from slot 0:
	ID3D11Buffer *targets[kSoSlots];
	context->SOGetTargets(first + num, targets);
	ReleaseAll(targets, first + num);

	std::copy_n(targets + first, num, buffers);
}

ViewportSet FetchViewports(ID3D11DeviceContext1 *context)
{
	ViewportSet set;
	set.num = kViewportSlots;
	context->RSGetViewports(&set.num, set.viewports);
	return set;
}

ScissorSet FetchScissorRects(ID3D11DeviceContext1 *context)
{
	ScissorSet set;
	set.num = kViewportSlots;
	context->RSGetScissorRects(&set.num, set.rects);
	return set;
}

ID3D11RasterizerState *FetchRasterizerState(ID3D11DeviceContext1 *context)
{
	ID3D11RasterizerState *state = nullptr;
	context->RSGetState(&state);

	if (state)
		state->Release();
	return state;
}

BlendBinding FetchBlendState(ID3D11DeviceContext1 *context)
{
	BlendBinding binding;
	context->OMGetBlendState(&binding.state, binding.factor, &binding.sample_mask);

	if (binding.state)
		binding.state->Release();
	return binding;
}

DepthStencilBinding FetchDepthStencilState(ID3D11DeviceContext1 *context)
{
	DepthStencilBinding binding;
	context->OMGetDepthStencilState(&binding.state, &binding.stencil_ref);

	if (binding.state)
		binding.state->Release();
	return binding;
}

} // namespace

bool StageFromShaderType(wchar_t shader_type, Stage *stage)
{
	switch (shader_type) {
		case L'v': *stage = Stage::VS; return true;
		case L'h': *stage = Stage::HS; return true;
		case L'd': *stage = Stage::DS; return true;
		case L'g': *stage = Stage::GS; return true;
		case L'p': *stage = Stage::PS; return true;
		case L'c': *stage = Stage::CS; return true;
	}
	return false;
}

void D3D11StateTracker::OnOutputBind(bool views_bound, bool buffers_bound)
{
	MarkInputsUnknown();

	if (views_bound)
		mOutputsMayBeBound = true;
	if (buffers_bound)
		mBufferOutputsMayBeBound = true;
}

void D3D11StateTracker::MarkInputsUnknown()
{
	for (StageTables &stage : mStages) {
		stage.srvs.MarkAllUnknown();
		stage.cbs.MarkAllUnknown();
	}

	mVertexBuffers.MarkAllUnknown();
	mIndexBuffer.MarkUnknown();
}

void D3D11StateTracker::RecordShader(Stage stage, ID3D11DeviceChild *shader, UINT num_class_instances)
{
	ShaderBinding binding;
	binding.shader = shader;
	binding.has_class_instances = num_class_instances != 0;

	mStages[(unsigned)stage].shader.Set(binding);
}

void D3D11StateTracker::RecordConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer *const *buffers,
		const UINT *cb_first, const UINT *cb_num)
{
	if (!xxmi::RangeFits(first, num, kCbSlots))
		return;

	auto &table = mStages[(unsigned)stage].cbs;
	ConstantBufferBinding bindings[kCbSlots];

	for (UINT i = 0; i < num; i++) {
		bindings[i].buffer = buffers ? buffers[i] : nullptr;
		bindings[i].first = cb_first ? cb_first[i] : 0;
		bindings[i].num = cb_num ? cb_num[i] : 0;
	}
	table.SetRange(first, num, bindings);

	for (UINT i = 0; i < num; i++) {
		bool whole = !cb_num || (!bindings[i].first && bindings[i].num >= kWholeBufferConstants);
		bool unbound = !bindings[i].buffer;

		// The window Get reports for an empty slot is not documented, so it is read back:
		if (unbound || whole || mBufferOutputsMayBeBound)
			table.MarkUnknown(first + i, 1);
	}
}

void D3D11StateTracker::RecordShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView *const *views)
{
	if (!xxmi::RangeFits(first, num, kSrvSlots))
		return;

	auto &table = mStages[(unsigned)stage].srvs;
	table.SetRange(first, num, views);

	if (mOutputsMayBeBound)
		MarkNonNullUnknown(table, first, num, views);
}

void D3D11StateTracker::RecordSamplers(Stage stage, UINT first, UINT num, ID3D11SamplerState *const *samplers)
{
	if (!xxmi::RangeFits(first, num, kSamplerSlots))
		return;

	mStages[(unsigned)stage].samplers.SetRange(first, num, samplers);
}

void D3D11StateTracker::RecordComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView *const *uavs)
{
	if (!xxmi::RangeFits(first, num, kUavSlots))
		return;

	mComputeUavs.SetRange(first, num, uavs);

	bool bound = AnyNonNull(uavs, num);
	OnOutputBind(bound, bound);
}

void D3D11StateTracker::RecordRenderTargets(UINT num, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv)
{
	if (!xxmi::RangeFits(0, num, kRtvSlots))
		return;

	xxmi::ApplyRenderTargets(mRenderTargets, mDepthStencil, num, rtvs, dsv);

	// Whether this unbinds the UAVs is not something the docs settle:
	mOutputMergerUavs.MarkAllUnknown();

	OnOutputBind(dsv || AnyNonNull(rtvs, num), false);
}

void D3D11StateTracker::RecordRenderTargetsAndUavs(UINT num_rtvs, ID3D11RenderTargetView *const *rtvs,
		ID3D11DepthStencilView *dsv, UINT uav_start, UINT num_uavs, ID3D11UnorderedAccessView *const *uavs)
{
	if (num_rtvs != xxmi::kKeepBinding && !xxmi::RangeFits(0, num_rtvs, kRtvSlots))
		return;
	if (num_uavs != xxmi::kKeepBinding && !xxmi::RangeFits(uav_start, num_uavs, kUavSlots))
		return;

	xxmi::ApplyRenderTargets(mRenderTargets, mDepthStencil, num_rtvs, rtvs, dsv);

	// The render targets and the UAVs share the output slots.
	// New targets can take over UAV slots below them; UAVs bound over kept targets unbind the ones from their start slot up:
	if (num_rtvs != xxmi::kKeepBinding)
		mOutputMergerUavs.MarkUnknown(0, num_rtvs);
	else if (num_uavs != xxmi::kKeepBinding)
		mRenderTargets.MarkUnknown(uav_start, kRtvSlots);

	xxmi::ApplyOutputMergerUavs(mOutputMergerUavs, uav_start, num_uavs, uavs);

	bool uavs_bound = num_uavs != xxmi::kKeepBinding && AnyNonNull(uavs, num_uavs);
	bool rtvs_bound = num_rtvs != xxmi::kKeepBinding && (dsv || AnyNonNull(rtvs, num_rtvs));
	OnOutputBind(uavs_bound || rtvs_bound, uavs_bound);
}

void D3D11StateTracker::RecordStreamOutputTargets(UINT num, ID3D11Buffer *const *buffers)
{
	if (!xxmi::RangeFits(0, num, kSoSlots))
		return;

	mStreamOutputTargets.SetRange(0, num, buffers);
	mStreamOutputTargets.NullFrom(num);

	bool bound = AnyNonNull(buffers, num);
	OnOutputBind(bound, bound);
}

void D3D11StateTracker::RecordVertexBuffers(UINT first, UINT num, ID3D11Buffer *const *buffers,
		const UINT *strides, const UINT *offsets)
{
	if (!xxmi::RangeFits(first, num, kVbSlots))
		return;

	VertexBufferBinding bindings[kVbSlots];

	for (UINT i = 0; i < num; i++) {
		bindings[i].buffer = buffers ? buffers[i] : nullptr;
		bindings[i].stride = strides ? strides[i] : 0;
		bindings[i].offset = offsets ? offsets[i] : 0;
	}
	mVertexBuffers.SetRange(first, num, bindings);

	if (!mBufferOutputsMayBeBound)
		return;

	for (UINT i = 0; i < num; i++) {
		if (bindings[i].buffer)
			mVertexBuffers.MarkUnknown(first + i, 1);
	}
}

void D3D11StateTracker::RecordIndexBuffer(ID3D11Buffer *buffer, DXGI_FORMAT format, UINT offset)
{
	IndexBufferBinding binding;
	binding.buffer = buffer;
	binding.format = format;
	binding.offset = offset;

	mIndexBuffer.Set(binding);

	if (buffer && mBufferOutputsMayBeBound)
		mIndexBuffer.MarkUnknown();
}

void D3D11StateTracker::RecordTopology(D3D11_PRIMITIVE_TOPOLOGY topology)
{
	mTopology.Set(topology);
}

void D3D11StateTracker::RecordInputLayout(ID3D11InputLayout *layout)
{
	mInputLayout.Set(layout);
}

void D3D11StateTracker::RecordViewports(UINT num, const D3D11_VIEWPORT *viewports)
{
	if (!xxmi::RangeFits(0, num, kViewportSlots))
		return;

	ViewportSet set;
	set.num = num;

	if (viewports)
		std::copy_n(viewports, set.num, set.viewports);
	mViewports.Set(set);
}

void D3D11StateTracker::RecordScissorRects(UINT num, const D3D11_RECT *rects)
{
	if (!xxmi::RangeFits(0, num, kViewportSlots))
		return;

	ScissorSet set;
	set.num = num;

	if (rects)
		std::copy_n(rects, set.num, set.rects);
	mScissorRects.Set(set);
}

void D3D11StateTracker::RecordRasterizerState(ID3D11RasterizerState *state)
{
	mRasterizerState.Set(state);
}

void D3D11StateTracker::RecordBlendState(ID3D11BlendState *state, const FLOAT *factor, UINT sample_mask)
{
	BlendBinding binding;
	binding.state = state;
	binding.sample_mask = sample_mask;

	// No factor means the default one, which the binding starts with:
	if (factor)
		std::copy_n(factor, 4, binding.factor);
	mBlend.Set(binding);
}

void D3D11StateTracker::RecordDepthStencilState(ID3D11DepthStencilState *state, UINT stencil_ref)
{
	DepthStencilBinding binding;
	binding.state = state;
	binding.stencil_ref = stencil_ref;

	mDepthStencilState.Set(binding);
}

void D3D11StateTracker::Reset()
{
	for (StageTables &stage : mStages) {
		stage.srvs.Reset();
		stage.cbs.Reset();
		stage.samplers.Reset();
		stage.shader.Reset();
	}

	mComputeUavs.Reset();
	mOutputMergerUavs.Reset();
	mRenderTargets.Reset();
	mDepthStencil.Reset();
	mStreamOutputTargets.Reset();
	mVertexBuffers.Reset();
	mIndexBuffer.Reset();
	mTopology.Reset();
	mInputLayout.Reset();
	mViewports.Reset();
	mScissorRects.Reset();
	mRasterizerState.Reset();
	mBlend.Reset();
	mDepthStencilState.Reset();

	mOutputsMayBeBound = false;
	mBufferOutputsMayBeBound = false;
}

void D3D11StateTracker::MarkAllUnknown()
{
	for (unsigned i = 0; i < kStageCount; i++)
		MarkStageUnknown((Stage)i);

	mOutputMergerUavs.MarkAllUnknown();
	mStreamOutputTargets.MarkAllUnknown();
	mVertexBuffers.MarkAllUnknown();
	mIndexBuffer.MarkUnknown();
	mTopology.MarkUnknown();
	mInputLayout.MarkUnknown();
	mViewports.MarkUnknown();
	mScissorRects.MarkUnknown();
	mRasterizerState.MarkUnknown();
	mBlend.MarkUnknown();
	mDepthStencilState.MarkUnknown();
	MarkRenderTargetsUnknown();

	mOutputsMayBeBound = true;
	mBufferOutputsMayBeBound = true;
}

void D3D11StateTracker::MarkRenderTargetsUnknown()
{
	mRenderTargets.MarkAllUnknown();
	mDepthStencil.MarkUnknown();
	mOutputMergerUavs.MarkAllUnknown();
}

void D3D11StateTracker::MarkStageUnknown(Stage stage)
{
	StageTables &tables = mStages[(unsigned)stage];
	tables.srvs.MarkAllUnknown();
	tables.cbs.MarkAllUnknown();
	tables.samplers.MarkAllUnknown();
	tables.shader.MarkUnknown();

	if (stage == Stage::CS)
		mComputeUavs.MarkAllUnknown();
}

ID3D11DeviceChild *D3D11StateTracker::Shader(Stage stage)
{
	auto fetch = [&] { return FetchShader(mContext, stage); };
	ShaderBinding binding = mStages[(unsigned)stage].shader.Read(fetch);

	Verify("shader", (int)stage, binding, fetch);
	return binding.shader;
}

bool D3D11StateTracker::HasClassInstances(Stage stage)
{
	auto fetch = [&] { return FetchShader(mContext, stage); };
	ShaderBinding binding = mStages[(unsigned)stage].shader.Read(fetch);

	Verify("shader", (int)stage, binding, fetch);
	return binding.has_class_instances;
}

void D3D11StateTracker::ConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer **buffers, UINT *cb_first, UINT *cb_num)
{
	ConstantBufferBinding bindings[kCbSlots];
	auto fetch = [&](UINT from, UINT count, ConstantBufferBinding *out) {
		FetchConstantBuffers(mContext, stage, from, count, out);
	};

	if (!ReadRange(mStages[(unsigned)stage].cbs, "cb", (int)stage, first, num, bindings, fetch))
		return;

	for (UINT i = 0; i < num; i++) {
		buffers[i] = bindings[i].buffer;
		cb_first[i] = bindings[i].first;
		cb_num[i] = bindings[i].num;
	}
}

void D3D11StateTracker::ShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView **views)
{
	ReadRange(mStages[(unsigned)stage].srvs, "srv", (int)stage, first, num, views,
		[&](UINT from, UINT count, ID3D11ShaderResourceView **out) { FetchShaderResources(mContext, stage, from, count, out); });
}

void D3D11StateTracker::Samplers(Stage stage, UINT first, UINT num, ID3D11SamplerState **samplers)
{
	ReadRange(mStages[(unsigned)stage].samplers, "sampler", (int)stage, first, num, samplers,
		[&](UINT from, UINT count, ID3D11SamplerState **out) { FetchSamplers(mContext, stage, from, count, out); });
}

void D3D11StateTracker::ComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	ReadRange(mComputeUavs, "uav", (int)Stage::CS, first, num, uavs,
		[&](UINT from, UINT count, ID3D11UnorderedAccessView **out) { FetchComputeUavs(mContext, from, count, out); });
}

void D3D11StateTracker::OutputMergerUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	ReadRange(mOutputMergerUavs, "om uav", (int)Stage::PS, first, num, uavs,
		[&](UINT from, UINT count, ID3D11UnorderedAccessView **out) { FetchOutputMergerUavs(mContext, from, count, out); });
}

void D3D11StateTracker::RenderTargets(UINT num, ID3D11RenderTargetView **rtvs)
{
	ReadRange(mRenderTargets, "rtv", kNoStage, 0, num, rtvs,
		[&](UINT from, UINT count, ID3D11RenderTargetView **out) { FetchRenderTargets(mContext, from, count, out); });
}

ID3D11DepthStencilView *D3D11StateTracker::DepthStencil()
{
	auto fetch = [&] { return FetchDepthStencil(mContext); };
	ID3D11DepthStencilView *dsv = mDepthStencil.Read(fetch);

	Verify("dsv", kNoStage, dsv, fetch);
	return dsv;
}

void D3D11StateTracker::StreamOutputTargets(UINT num, ID3D11Buffer **buffers)
{
	ReadRange(mStreamOutputTargets, "so", kNoStage, 0, num, buffers,
		[&](UINT from, UINT count, ID3D11Buffer **out) { FetchStreamOutputTargets(mContext, from, count, out); });
}

void D3D11StateTracker::VertexBuffers(UINT first, UINT num, ID3D11Buffer **buffers, UINT *strides, UINT *offsets)
{
	VertexBufferBinding bindings[kVbSlots];
	auto fetch = [&](UINT from, UINT count, VertexBufferBinding *out) { FetchVertexBuffers(mContext, from, count, out); };

	if (!ReadRange(mVertexBuffers, "vb", kNoStage, first, num, bindings, fetch))
		return;

	for (UINT i = 0; i < num; i++) {
		buffers[i] = bindings[i].buffer;
		strides[i] = bindings[i].stride;
		offsets[i] = bindings[i].offset;
	}
}

IndexBufferBinding D3D11StateTracker::IndexBuffer()
{
	auto fetch = [&] { return FetchIndexBuffer(mContext); };
	IndexBufferBinding binding = mIndexBuffer.Read(fetch);

	Verify("ib", kNoStage, binding, fetch);
	return binding;
}

D3D11_PRIMITIVE_TOPOLOGY D3D11StateTracker::Topology()
{
	auto fetch = [&] { return FetchTopology(mContext); };
	D3D11_PRIMITIVE_TOPOLOGY topology = mTopology.Read(fetch);

	Verify("topology", kNoStage, topology, fetch);
	return topology;
}

ID3D11InputLayout *D3D11StateTracker::InputLayout()
{
	auto fetch = [&] { return FetchInputLayout(mContext); };
	ID3D11InputLayout *layout = mInputLayout.Read(fetch);

	Verify("input layout", kNoStage, layout, fetch);
	return layout;
}

UINT D3D11StateTracker::Viewports(UINT capacity, D3D11_VIEWPORT *viewports)
{
	auto fetch = [&] { return FetchViewports(mContext); };
	ViewportSet set = mViewports.Read(fetch);

	Verify("viewports", kNoStage, set, fetch);

	if (viewports)
		std::copy_n(set.viewports, std::min(capacity, set.num), viewports);
	return set.num;
}

UINT D3D11StateTracker::ScissorRects(UINT capacity, D3D11_RECT *rects)
{
	auto fetch = [&] { return FetchScissorRects(mContext); };
	ScissorSet set = mScissorRects.Read(fetch);

	Verify("scissor rects", kNoStage, set, fetch);

	if (rects)
		std::copy_n(set.rects, std::min(capacity, set.num), rects);
	return set.num;
}

ID3D11RasterizerState *D3D11StateTracker::RasterizerState()
{
	auto fetch = [&] { return FetchRasterizerState(mContext); };
	ID3D11RasterizerState *state = mRasterizerState.Read(fetch);

	Verify("rasterizer state", kNoStage, state, fetch);
	return state;
}

BlendBinding D3D11StateTracker::BlendState()
{
	auto fetch = [&] { return FetchBlendState(mContext); };
	BlendBinding binding = mBlend.Read(fetch);

	Verify("blend state", kNoStage, binding, fetch);
	return binding;
}

DepthStencilBinding D3D11StateTracker::DepthStencilState()
{
	auto fetch = [&] { return FetchDepthStencilState(mContext); };
	DepthStencilBinding binding = mDepthStencilState.Read(fetch);

	Verify("depth stencil state", kNoStage, binding, fetch);
	return binding;
}

} // namespace xxmi::d3d11
