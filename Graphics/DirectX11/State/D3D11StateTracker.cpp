#include "D3D11StateTracker.h"

#include <cassert>
#include <algorithm>

#include "../../Common/log.h"
#include "../Resources/D3D11GpuWrites.h"

namespace xxmi::d3d11 {

using xxmi::PointerGetter;
using xxmi::PointerRead;
using xxmi::PointerSlots;
using xxmi::ReadPointerRange;

namespace {

constexpr UINT kWholeBufferConstants = D3D11_REQ_CONSTANT_BUFFER_ELEMENT_COUNT;
constexpr const char *kStageNames[kStageCount] = { "vs", "hs", "ds", "gs", "ps", "cs" };
constexpr int kNoStage = -1;

static_assert(D3D11_KEEP_RENDER_TARGETS_AND_DEPTH_STENCIL == xxmi::kKeepBinding, "keep sentinel");
static_assert(D3D11_KEEP_UNORDERED_ACCESS_VIEWS == xxmi::kKeepBinding, "keep sentinel");

// The widest table a ranged read can ask for; only the verify build keeps a buffer of it.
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

// What a getter is asked about; the stage only matters to the tables that exist per stage.
struct FetchTarget {
	ID3D11DeviceContext1 *context;
	Stage stage = Stage::VS;
};

// The tables hold their pointers untyped; these are the places where that is undone.
template <typename T>
T **As(void **items)
{
	return reinterpret_cast<T **>(items);
}

template <typename T>
void **Raw(T **items)
{
	return reinterpret_cast<void **>(items);
}

template <typename T>
void *const *Raw(T *const *items)
{
	return reinterpret_cast<void *const *>(items);
}

// Get calls hand out a reference that the context's own binding already covers,
// so it is dropped at once and the pointers stay raw:
void ReleaseAll(void *const *items, UINT num)
{
	for (UINT i = 0; i < num; i++) {
		if (items[i])
			static_cast<IUnknown *>(items[i])->Release();
	}
}

// What a draw or dispatch may write is the cached buffers among what is bound; the rest is left out of the list.
// Nothing is listed while the resource data cache is off, so a bind costs nothing then.
template <typename Item>
void RecordGpuWrites(xxmi::GpuWriteTargets &targets, xxmi::GpuWriteCategory category, UINT first, UINT num, Item *const *items)
{
	if (G->resources.cache_resource_data == DataCacheBindFlags::INVALID)
		return;

	void *buffers[xxmi::GpuWriteTargets::kMaxSlots] = {};
	num = std::min<UINT>(num, xxmi::GpuWriteTargets::kMaxSlots);

	for (UINT i = 0; i < num; i++)
		buffers[i] = items && items[i] ? CachedBufferOf(items[i]) : nullptr;

	targets.SetRange(category, first, num, buffers);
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

// One getter per kind of table; the stage, where there is one, comes with the target.
// Each fills out with what the context has bound, without owning it.
FetchTarget &Target(void *context)
{
	return *static_cast<FetchTarget *>(context);
}

void GetShaderResources(void *context, UINT first, UINT num, void **out)
{
	FetchTarget &target = Target(context);
	(target.context->*kGetShaderResources[(unsigned)target.stage])(first, num, As<ID3D11ShaderResourceView>(out));
	ReleaseAll(out, num);
}

void GetSamplers(void *context, UINT first, UINT num, void **out)
{
	FetchTarget &target = Target(context);
	(target.context->*kGetSamplers[(unsigned)target.stage])(first, num, As<ID3D11SamplerState>(out));
	ReleaseAll(out, num);
}

void GetConstantBufferPointers(void *context, UINT first, UINT num, void **out)
{
	FetchTarget &target = Target(context);
	(target.context->*kGetConstantBuffers[(unsigned)target.stage])(first, num, As<ID3D11Buffer>(out), nullptr, nullptr);
	ReleaseAll(out, num);
}

void GetComputeUavs(void *context, UINT first, UINT num, void **out)
{
	Target(context).context->CSGetUnorderedAccessViews(first, num, As<ID3D11UnorderedAccessView>(out));
	ReleaseAll(out, num);
}

void GetOutputMergerUavs(void *context, UINT first, UINT num, void **out)
{
	Target(context).context->OMGetRenderTargetsAndUnorderedAccessViews(0, nullptr, nullptr, first, num,
			As<ID3D11UnorderedAccessView>(out));
	ReleaseAll(out, num);
}

void GetRenderTargets(void *context, UINT first, UINT num, void **out)
{
	// Asking for the first n views is all the API offers:
	ID3D11RenderTargetView *views[kRtvSlots];
	Target(context).context->OMGetRenderTargets(first + num, views, nullptr);
	ReleaseAll(Raw(views), first + num);

	std::copy_n(Raw(views) + first, num, out);
}

void GetStreamOutputTargets(void *context, UINT first, UINT num, void **out)
{
	// Likewise from slot 0:
	ID3D11Buffer *targets[kSoSlots];
	Target(context).context->SOGetTargets(first + num, targets);
	ReleaseAll(Raw(targets), first + num);

	std::copy_n(Raw(targets) + first, num, out);
}

void GetVertexBufferPointers(void *context, UINT first, UINT num, void **out)
{
	Target(context).context->IAGetVertexBuffers(first, num, As<ID3D11Buffer>(out), nullptr, nullptr);
	ReleaseAll(out, num);
}

// The side data of a slot is asked for on its own, into the arrays that hold it.
using SideFetch = void (*)(const FetchTarget &target, UINT first, UINT num, UINT *side_a, UINT *side_b);

void FetchConstantBufferWindows(const FetchTarget &target, UINT first, UINT num, UINT *windows_first, UINT *windows_num)
{
	ID3D11Buffer *buffers[kCbSlots];
	(target.context->*kGetConstantBuffers[(unsigned)target.stage])(first, num, buffers, windows_first, windows_num);
	ReleaseAll(Raw(buffers), num);
}

void FetchVertexBufferLayouts(const FetchTarget &target, UINT first, UINT num, UINT *strides, UINT *offsets)
{
	ID3D11Buffer *buffers[kVbSlots];
	target.context->IAGetVertexBuffers(first, num, buffers, strides, offsets);
	ReleaseAll(Raw(buffers), num);
}

void VerifyPointers([[maybe_unused]] const char *what, [[maybe_unused]] int stage, [[maybe_unused]] UINT first, [[maybe_unused]] UINT num,
		[[maybe_unused]] void *const *tracked, [[maybe_unused]] PointerGetter get, [[maybe_unused]] FetchTarget &target)
{
	if constexpr (XXMI_STATE_TRACKER_VERIFY) {
		void *real[kMaxRange];
		get(&target, first, num, real);

		for (UINT i = 0; i < num; i++) {
			if (tracked[i] != real[i])
				ReportMismatch(what, stage, first + i);
		}
	}
}

void VerifySide([[maybe_unused]] const char *what, [[maybe_unused]] int stage, [[maybe_unused]] SideFetch fetch,
		[[maybe_unused]] const FetchTarget &target, [[maybe_unused]] UINT first, [[maybe_unused]] UINT num,
		[[maybe_unused]] const UINT *tracked_a, [[maybe_unused]] const UINT *tracked_b)
{
	if constexpr (XXMI_STATE_TRACKER_VERIFY) {
		UINT real_a[kMaxRange];
		UINT real_b[kMaxRange];
		fetch(target, first, num, real_a, real_b);

		for (UINT i = 0; i < num; i++) {
			if (tracked_a[first + i] != real_a[i] || tracked_b[first + i] != real_b[i])
				ReportMismatch(what, stage, first + i);
		}
	}
}

// 64 UAV slots from feature level 11.1 and 8 below it, whatever the table can hold.
unsigned UavCapOf(ID3D11Device *device)
{
	if (device->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_1)
		return D3D11_1_UAV_SLOT_COUNT;
	return D3D11_PS_CS_UAV_REGISTER_COUNT;
}

// The entries a Set call just wrote are known.
// A read of anything unknown asks the context for the whole range at once, and keeps what it says.
// Rejected is a range D3D11 would reject, which leaves out untouched as a Get call does.
PointerRead ReadTracked(PointerSlots table, const char *what, int stage, UINT first, UINT num, void **out,
		PointerGetter get, FetchTarget &target)
{
	PointerRead read = ReadPointerRange(table, first, num, out, get, &target);

	if (read == PointerRead::Mirrored)
		VerifyPointers(what, stage, first, num, out, get, target);
	return read;
}

// The side arrays of a table, read the way its pointers were: kept ones are copied, fetched ones are asked for and kept.
void ReadSide(PointerRead read, const char *what, int stage, SideFetch fetch, const FetchTarget &target, UINT first, UINT num,
		UINT *side_a, UINT *side_b, UINT *out_a, UINT *out_b)
{
	if (read == PointerRead::Fetched)
		fetch(target, first, num, side_a + first, side_b + first);
	else
		VerifySide(what, stage, fetch, target, first, num, side_a, side_b);

	std::copy_n(side_a + first, num, out_a);
	std::copy_n(side_b + first, num, out_b);
}

// Nothing bound is known, and its side data is zero.
void ResetWindows(PointerSlots slots, UINT *side_a, UINT *side_b)
{
	slots.Reset();
	std::fill_n(side_a, slots.Slots(), 0u);
	std::fill_n(side_b, slots.Slots(), 0u);
}

// A Set call without the array leaves the side data zero.
void RecordSide(UINT *side, UINT first, UINT num, const UINT *src)
{
	if (src)
		std::copy_n(src, num, side + first);
	else
		std::fill_n(side + first, num, 0u);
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

ID3D11DepthStencilView *FetchDepthStencil(ID3D11DeviceContext1 *context)
{
	ID3D11DepthStencilView *dsv = nullptr;
	context->OMGetRenderTargets(0, nullptr, &dsv);

	if (dsv)
		dsv->Release();
	return dsv;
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

D3D11StateTracker::D3D11StateTracker(ID3D11DeviceContext1 *context, ID3D11Device *device) :
	mContext(context),
	mUavCap(UavCapOf(device))
{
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
		stage.srvs.View().MarkAllUnknown();
		stage.cbs.buffers.View().MarkAllUnknown();
	}

	mVertexBuffers.buffers.View().MarkAllUnknown();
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

	ConstantBufferTable &table = mStages[(unsigned)stage].cbs;
	PointerSlots slots = table.buffers.View();

	slots.SetRange(first, num, Raw(buffers));
	RecordSide(table.first, first, num, cb_first);
	RecordSide(table.num, first, num, cb_num);

	for (UINT i = 0; i < num; i++) {
		bool whole = !cb_num || (!table.first[first + i] && table.num[first + i] >= kWholeBufferConstants);
		bool unbound = !buffers || !buffers[i];

		// The window Get reports for an empty slot is not documented, so it is read back:
		if (unbound || whole || mBufferOutputsMayBeBound)
			slots.MarkUnknown(first + i, 1);
	}
}

void D3D11StateTracker::RecordShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView *const *views)
{
	if (!xxmi::RangeFits(first, num, kSrvSlots))
		return;

	PointerSlots slots = mStages[(unsigned)stage].srvs.View();
	slots.SetRange(first, num, Raw(views));

	if (mOutputsMayBeBound)
		slots.MarkNonNullUnknown(first, num, Raw(views));
}

void D3D11StateTracker::RecordSamplers(Stage stage, UINT first, UINT num, ID3D11SamplerState *const *samplers)
{
	if (!xxmi::RangeFits(first, num, kSamplerSlots))
		return;

	mStages[(unsigned)stage].samplers.View().SetRange(first, num, Raw(samplers));
}

void D3D11StateTracker::RecordComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView *const *uavs)
{
	if (!xxmi::RangeFits(first, num, kUavSlots))
		return;

	mComputeUavs.View().SetRangeWithinCap(first, num, Raw(uavs), mUavCap);

	// A range past the cap is dropped by the runtime, so it writes nothing:
	if (xxmi::RangeFits(first, num, mUavCap))
		RecordGpuWrites(mGpuWriteTargets, xxmi::GpuWriteCategory::COMPUTE, first, num, uavs);

	bool bound = xxmi::AnyNonNull(Raw(uavs), num);
	OnOutputBind(bound, bound);
}

void D3D11StateTracker::RecordRenderTargets(UINT num, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv)
{
	if (!xxmi::RangeFits(0, num, kRtvSlots))
		return;

	PointerSlots targets = mRenderTargets.View();
	if (xxmi::ApplyRenderTargets(targets, num, Raw(rtvs)))
		mDepthStencil.Set(dsv);

	// Whether this unbinds the UAVs is not something the docs settle:
	mOutputMergerUavs.View().MarkAllUnknown();
	// Only overlapping slots are surely unbound; keeping the rest at worst costs a readback.
	if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID)
		mGpuWriteTargets.SetRange(xxmi::GpuWriteCategory::OUTPUT_MERGER, 0, num, nullptr);

	OnOutputBind(dsv || xxmi::AnyNonNull(Raw(rtvs), num), false);
}

void D3D11StateTracker::RecordRenderTargetsAndUavs(UINT num_rtvs, ID3D11RenderTargetView *const *rtvs,
		ID3D11DepthStencilView *dsv, UINT uav_start, UINT num_uavs, ID3D11UnorderedAccessView *const *uavs)
{
	if (num_rtvs != xxmi::kKeepBinding && !xxmi::RangeFits(0, num_rtvs, kRtvSlots))
		return;
	if (num_uavs != xxmi::kKeepBinding && !xxmi::RangeFits(uav_start, num_uavs, kUavSlots))
		return;

	PointerSlots targets = mRenderTargets.View();
	PointerSlots output_uavs = mOutputMergerUavs.View();

	bool uavs_bound = num_uavs != xxmi::kKeepBinding && xxmi::AnyNonNull(Raw(uavs), num_uavs);
	bool rtvs_bound = num_rtvs != xxmi::kKeepBinding && (dsv || xxmi::AnyNonNull(Raw(rtvs), num_rtvs));

	if (xxmi::OutputMergerUavsPastCap(uav_start, num_uavs, mUavCap)) {
		if (xxmi::MarkDroppedOutputMerger(targets, output_uavs, num_rtvs))
			mDepthStencil.MarkUnknown();

		OnOutputBind(uavs_bound || rtvs_bound, uavs_bound);
		return;
	}

	if (xxmi::ApplyRenderTargets(targets, num_rtvs, Raw(rtvs)))
		mDepthStencil.Set(dsv);

	// The render targets and the UAVs share the output slots.
	// New targets can take over UAV slots below them; UAVs bound over kept targets unbind the ones from their start slot up:
	if (num_rtvs != xxmi::kKeepBinding) {
		output_uavs.MarkUnknown(0, num_rtvs);
		if (G->resources.cache_resource_data != DataCacheBindFlags::INVALID)
			mGpuWriteTargets.SetRange(xxmi::GpuWriteCategory::OUTPUT_MERGER, 0, num_rtvs, nullptr);
	} else if (num_uavs != xxmi::kKeepBinding)
		targets.MarkUnknown(uav_start, kRtvSlots);

	xxmi::ApplyOutputMergerUavs(output_uavs, uav_start, num_uavs, Raw(uavs), mUavCap);

	// As with the mirror, the slots outside the new range keep what they hold:
	if (num_uavs != xxmi::kKeepBinding)
		RecordGpuWrites(mGpuWriteTargets, xxmi::GpuWriteCategory::OUTPUT_MERGER, uav_start, num_uavs, uavs);

	OnOutputBind(uavs_bound || rtvs_bound, uavs_bound);
}

void D3D11StateTracker::RecordStreamOutputTargets(UINT num, ID3D11Buffer *const *buffers)
{
	if (!xxmi::RangeFits(0, num, kSoSlots))
		return;

	PointerSlots slots = mStreamOutputTargets.View();
	slots.SetRange(0, num, Raw(buffers));
	slots.NullFrom(num);

	mGpuWriteTargets.Clear(xxmi::GpuWriteCategory::STREAM_OUTPUT);
	RecordGpuWrites(mGpuWriteTargets, xxmi::GpuWriteCategory::STREAM_OUTPUT, 0, num, buffers);

	bool bound = xxmi::AnyNonNull(Raw(buffers), num);
	OnOutputBind(bound, bound);
}

void D3D11StateTracker::RecordVertexBuffers(UINT first, UINT num, ID3D11Buffer *const *buffers,
		const UINT *strides, const UINT *offsets)
{
	if (!xxmi::RangeFits(first, num, kVbSlots))
		return;

	PointerSlots slots = mVertexBuffers.buffers.View();
	slots.SetRange(first, num, Raw(buffers));
	RecordSide(mVertexBuffers.stride, first, num, strides);
	RecordSide(mVertexBuffers.offset, first, num, offsets);

	if (mBufferOutputsMayBeBound)
		slots.MarkNonNullUnknown(first, num, Raw(buffers));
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
		stage.srvs.View().Reset();
		ResetWindows(stage.cbs.buffers.View(), stage.cbs.first, stage.cbs.num);
		stage.samplers.View().Reset();
		stage.shader.Reset();
	}

	mComputeUavs.View().Reset();
	mOutputMergerUavs.View().Reset();
	mRenderTargets.View().Reset();
	mDepthStencil.Reset();
	mStreamOutputTargets.View().Reset();
	mGpuWriteTargets.ClearAll();
	ResetWindows(mVertexBuffers.buffers.View(), mVertexBuffers.stride, mVertexBuffers.offset);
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

	mOutputMergerUavs.View().MarkAllUnknown();
	mStreamOutputTargets.View().MarkAllUnknown();
	mVertexBuffers.buffers.View().MarkAllUnknown();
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
	mRenderTargets.View().MarkAllUnknown();
	mDepthStencil.MarkUnknown();
	mOutputMergerUavs.View().MarkAllUnknown();
}

void D3D11StateTracker::MarkStageUnknown(Stage stage)
{
	StageTables &tables = mStages[(unsigned)stage];
	tables.srvs.View().MarkAllUnknown();
	tables.cbs.buffers.View().MarkAllUnknown();
	tables.samplers.View().MarkAllUnknown();
	tables.shader.MarkUnknown();

	if (stage == Stage::CS)
		mComputeUavs.View().MarkAllUnknown();
}

bool D3D11StateTracker::IsShaderResourceBound(Stage stage, UINT slot, ID3D11ShaderResourceView *view)
{
	return mStages[(unsigned)stage].srvs.View().IsKnownAs(slot, view);
}

bool D3D11StateTracker::IsConstantBufferBound(Stage stage, UINT slot, ID3D11Buffer *buffer, UINT first, UINT num)
{
	ConstantBufferTable &table = mStages[(unsigned)stage].cbs;

	return table.buffers.View().IsKnownAs(slot, buffer) && table.first[slot] == first && table.num[slot] == num;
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
	ConstantBufferTable &table = mStages[(unsigned)stage].cbs;
	FetchTarget target = { mContext, stage };

	PointerRead read = ReadTracked(table.buffers.View(), "cb", (int)stage, first, num, Raw(buffers), GetConstantBufferPointers, target);
	if (read == PointerRead::Rejected)
		return;

	ReadSide(read, "cb window", (int)stage, FetchConstantBufferWindows, target, first, num, table.first, table.num, cb_first, cb_num);
}

void D3D11StateTracker::ShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView **views)
{
	FetchTarget target = { mContext, stage };
	ReadTracked(mStages[(unsigned)stage].srvs.View(), "srv", (int)stage, first, num, Raw(views), GetShaderResources, target);
}

void D3D11StateTracker::Samplers(Stage stage, UINT first, UINT num, ID3D11SamplerState **samplers)
{
	FetchTarget target = { mContext, stage };
	ReadTracked(mStages[(unsigned)stage].samplers.View(), "sampler", (int)stage, first, num, Raw(samplers), GetSamplers, target);
}

void D3D11StateTracker::ComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	FetchTarget target = { mContext };
	ReadTracked(mComputeUavs.View(), "uav", (int)Stage::CS, first, num, Raw(uavs), GetComputeUavs, target);
}

void D3D11StateTracker::OutputMergerUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs)
{
	FetchTarget target = { mContext };
	ReadTracked(mOutputMergerUavs.View(), "om uav", (int)Stage::PS, first, num, Raw(uavs), GetOutputMergerUavs, target);
}

void D3D11StateTracker::RenderTargets(UINT num, ID3D11RenderTargetView **rtvs)
{
	FetchTarget target = { mContext };
	ReadTracked(mRenderTargets.View(), "rtv", kNoStage, 0, num, Raw(rtvs), GetRenderTargets, target);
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
	FetchTarget target = { mContext };
	ReadTracked(mStreamOutputTargets.View(), "so", kNoStage, 0, num, Raw(buffers), GetStreamOutputTargets, target);
}

void D3D11StateTracker::VertexBuffers(UINT first, UINT num, ID3D11Buffer **buffers, UINT *strides, UINT *offsets)
{
	FetchTarget target = { mContext };

	PointerRead read = ReadTracked(mVertexBuffers.buffers.View(), "vb", kNoStage, first, num, Raw(buffers), GetVertexBufferPointers, target);
	if (read == PointerRead::Rejected)
		return;

	ReadSide(read, "vb layout", kNoStage, FetchVertexBufferLayouts, target, first, num, mVertexBuffers.stride, mVertexBuffers.offset, strides, offsets);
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
