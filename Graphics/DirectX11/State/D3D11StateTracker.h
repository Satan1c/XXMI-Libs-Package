#pragma once

#include <d3d11_1.h>
#include "Graphics/DirectX11/globals.h"
#include <cstring>
#include "Core/BoundSlots.h"

namespace xxmi::d3d11 {

// The buffer a resource is, when its bind flags select it for the resource data cache; null for anything else.
inline ID3D11Resource *CachedBufferOf(ID3D11Resource *resource)
{
	D3D11_RESOURCE_DIMENSION dim;
	resource->GetType(&dim);
	if (dim != D3D11_RESOURCE_DIMENSION_BUFFER)
		return nullptr;

	D3D11_BUFFER_DESC desc;
	static_cast<ID3D11Buffer *>(resource)->GetDesc(&desc);

	return (desc.BindFlags & static_cast<D3D11_BIND_FLAG>(G->resources.cache_resource_data)) ? resource : nullptr;
}

// The pointer outlives the reference taken to read it: the view holds one for as long as it lives.
inline ID3D11Resource *CachedBufferOf(ID3D11View *view)
{
	ID3D11Resource *resource = nullptr;
	view->GetResource(&resource);
	if (!resource)
		return nullptr;

	ID3D11Resource *buffer = CachedBufferOf(resource);
	resource->Release();
	return buffer;
}

} // namespace xxmi::d3d11

// Every tracker read also asks the real context and reports a difference,
// which is how a bind that got past the tracker shows up.
#ifndef XXMI_STATE_TRACKER_VERIFY
#ifdef _DEBUG
#define XXMI_STATE_TRACKER_VERIFY 1
#else
#define XXMI_STATE_TRACKER_VERIFY 0
#endif
#endif

// Every Record and read stays one call into the tracker's own file:
// whole-program optimization would otherwise paste each body into every bind site.
#ifdef _MSC_VER
#define XXMI_TRACKER_NOINLINE __declspec(noinline)
#else
#define XXMI_TRACKER_NOINLINE __attribute__((noinline))
#endif

namespace xxmi::d3d11 {

enum class Stage : unsigned { VS, HS, DS, GS, PS, CS };

constexpr unsigned kStageCount = 6;
constexpr unsigned kSrvSlots = D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
constexpr unsigned kCbSlots = D3D11_COMMONSHADER_CONSTANT_BUFFER_API_SLOT_COUNT;
constexpr unsigned kSamplerSlots = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
constexpr unsigned kUavSlots = D3D11_1_UAV_SLOT_COUNT;
constexpr unsigned kRtvSlots = D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT;
constexpr unsigned kVbSlots = D3D11_IA_VERTEX_INPUT_RESOURCE_SLOT_COUNT;
constexpr unsigned kSoSlots = D3D11_SO_STREAM_COUNT;
constexpr unsigned kViewportSlots = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;

// False for a letter that is not a shader stage of the script language (v, h, d, g, p or c).
bool StageFromShaderType(wchar_t shader_type, Stage *stage);

// The stage a shader interface belongs to, for the SetShader template:
template <class Shader> constexpr Stage ShaderStage();
template <> constexpr Stage ShaderStage<ID3D11VertexShader>() { return Stage::VS; }
template <> constexpr Stage ShaderStage<ID3D11HullShader>() { return Stage::HS; }
template <> constexpr Stage ShaderStage<ID3D11DomainShader>() { return Stage::DS; }
template <> constexpr Stage ShaderStage<ID3D11GeometryShader>() { return Stage::GS; }
template <> constexpr Stage ShaderStage<ID3D11PixelShader>() { return Stage::PS; }
template <> constexpr Stage ShaderStage<ID3D11ComputeShader>() { return Stage::CS; }

struct ShaderBinding {
	ID3D11DeviceChild *shader = nullptr;
	bool has_class_instances = false;

	bool operator==(const ShaderBinding &) const = default;
};

struct IndexBufferBinding {
	ID3D11Buffer *buffer = nullptr;
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
	UINT offset = 0;

	bool operator==(const IndexBufferBinding &) const = default;
};

struct BlendBinding {
	ID3D11BlendState *state = nullptr;
	FLOAT factor[4] = { 1, 1, 1, 1 };
	UINT sample_mask = 0xffffffff;

	bool operator==(const BlendBinding &o) const
	{
		return state == o.state && sample_mask == o.sample_mask && !memcmp(factor, o.factor, sizeof(factor));
	}
};

struct DepthStencilBinding {
	ID3D11DepthStencilState *state = nullptr;
	UINT stencil_ref = 0;

	bool operator==(const DepthStencilBinding &) const = default;
};

struct ViewportSet {
	UINT num = 0;
	D3D11_VIEWPORT viewports[kViewportSlots] = {};

	bool operator==(const ViewportSet &o) const
	{
		return num == o.num && !memcmp(viewports, o.viewports, num * sizeof(D3D11_VIEWPORT));
	}
};

struct ScissorSet {
	UINT num = 0;
	D3D11_RECT rects[kViewportSlots] = {};

	bool operator==(const ScissorSet &o) const
	{
		return num == o.num && !memcmp(rects, o.rects, num * sizeof(D3D11_RECT));
	}
};

// What one context has bound, mirrored as the pointers the context itself holds a reference on:
// no AddRef is taken, and nothing a read returns is owned by the caller.
// A caller that keeps one past the current call takes its own reference.
//
// Every entry is known or unknown. A Record call that is exactly what the runtime does marks entries known;
// a read of an unknown entry asks the context once, and what it says is kept.
// What D3D11 can do to a binding on its own is not predicted: those entries are marked unknown instead.
// (An output bind unbinds the inputs and the other outputs that share its resource.)
class D3D11StateTracker {
public:
	D3D11StateTracker(ID3D11DeviceContext1 *context, ID3D11Device *device);
	D3D11StateTracker(const D3D11StateTracker &) = delete;
	D3D11StateTracker &operator=(const D3D11StateTracker &) = delete;

	// For the bind helpers that make the call and record it together:
	ID3D11DeviceContext1 *Context() const { return mContext; }

	// Wrapped and internal binds, recorded after the call that reached D3D:
	// the arguments are the ones the call was made with.
	XXMI_TRACKER_NOINLINE void RecordShader(Stage stage, ID3D11DeviceChild *shader, UINT num_class_instances);
	XXMI_TRACKER_NOINLINE void RecordConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer *const *buffers,
			const UINT *cb_first, const UINT *cb_num);
	XXMI_TRACKER_NOINLINE void RecordShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView *const *views);
	XXMI_TRACKER_NOINLINE void RecordSamplers(Stage stage, UINT first, UINT num, ID3D11SamplerState *const *samplers);
	XXMI_TRACKER_NOINLINE void RecordComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView *const *uavs);
	XXMI_TRACKER_NOINLINE void RecordRenderTargets(UINT num, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv);
	XXMI_TRACKER_NOINLINE void RecordRenderTargetsAndUavs(UINT num_rtvs, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv,
			UINT uav_start, UINT num_uavs, ID3D11UnorderedAccessView *const *uavs);
	XXMI_TRACKER_NOINLINE void RecordStreamOutputTargets(UINT num, ID3D11Buffer *const *buffers);
	XXMI_TRACKER_NOINLINE void RecordVertexBuffers(UINT first, UINT num, ID3D11Buffer *const *buffers, const UINT *strides, const UINT *offsets);
	XXMI_TRACKER_NOINLINE void RecordIndexBuffer(ID3D11Buffer *buffer, DXGI_FORMAT format, UINT offset);
	XXMI_TRACKER_NOINLINE void RecordTopology(D3D11_PRIMITIVE_TOPOLOGY topology);
	XXMI_TRACKER_NOINLINE void RecordInputLayout(ID3D11InputLayout *layout);
	XXMI_TRACKER_NOINLINE void RecordViewports(UINT num, const D3D11_VIEWPORT *viewports);
	XXMI_TRACKER_NOINLINE void RecordScissorRects(UINT num, const D3D11_RECT *rects);
	XXMI_TRACKER_NOINLINE void RecordRasterizerState(ID3D11RasterizerState *state);
	XXMI_TRACKER_NOINLINE void RecordBlendState(ID3D11BlendState *state, const FLOAT *factor, UINT sample_mask);
	XXMI_TRACKER_NOINLINE void RecordDepthStencilState(ID3D11DepthStencilState *state, UINT stencil_ref);

	// The buffers behind the UAVs, render targets and stream output targets bound now, which a draw or dispatch may write:
	// only those the resource data cache holds, and only when it is on.
	const xxmi::GpuWriteTargets &GpuWrites() const { return mGpuWriteTargets; }

	// ClearState, and a command list that is executed or finished without restoring the state:
	// everything unbound, and known.
	XXMI_TRACKER_NOINLINE void Reset();

	// For a change the tracker was not told of, or one it cannot predict:
	XXMI_TRACKER_NOINLINE void MarkAllUnknown();
	XXMI_TRACKER_NOINLINE void MarkRenderTargetsUnknown();
	XXMI_TRACKER_NOINLINE void MarkStageUnknown(Stage stage);

	// Whether the slot is known to hold exactly this, so that binding it again would change nothing:
	XXMI_TRACKER_NOINLINE bool IsShaderResourceBound(Stage stage, UINT slot, ID3D11ShaderResourceView *view);
	XXMI_TRACKER_NOINLINE bool IsConstantBufferBound(Stage stage, UINT slot, ID3D11Buffer *buffer, UINT first, UINT num);

	XXMI_TRACKER_NOINLINE ID3D11DeviceChild *Shader(Stage stage);
	XXMI_TRACKER_NOINLINE bool HasClassInstances(Stage stage);
	XXMI_TRACKER_NOINLINE void ConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer **buffers, UINT *cb_first, UINT *cb_num);
	XXMI_TRACKER_NOINLINE void ShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView **views);
	XXMI_TRACKER_NOINLINE void Samplers(Stage stage, UINT first, UINT num, ID3D11SamplerState **samplers);
	// How many UAV slots a bind can use; a range past it is dropped.
	unsigned UavCap() const { return mUavCap; }
	XXMI_TRACKER_NOINLINE void ComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs);
	XXMI_TRACKER_NOINLINE void OutputMergerUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs);
	XXMI_TRACKER_NOINLINE void RenderTargets(UINT num, ID3D11RenderTargetView **rtvs);
	XXMI_TRACKER_NOINLINE ID3D11DepthStencilView *DepthStencil();
	XXMI_TRACKER_NOINLINE void StreamOutputTargets(UINT num, ID3D11Buffer **buffers);
	XXMI_TRACKER_NOINLINE void VertexBuffers(UINT first, UINT num, ID3D11Buffer **buffers, UINT *strides, UINT *offsets);
	XXMI_TRACKER_NOINLINE IndexBufferBinding IndexBuffer();
	XXMI_TRACKER_NOINLINE D3D11_PRIMITIVE_TOPOLOGY Topology();
	XXMI_TRACKER_NOINLINE ID3D11InputLayout *InputLayout();
	// Like RSGetViewports and RSGetScissorRects: the count is what is bound, whatever the capacity.
	XXMI_TRACKER_NOINLINE UINT Viewports(UINT capacity, D3D11_VIEWPORT *viewports);
	XXMI_TRACKER_NOINLINE UINT ScissorRects(UINT capacity, D3D11_RECT *rects);
	XXMI_TRACKER_NOINLINE ID3D11RasterizerState *RasterizerState();
	XXMI_TRACKER_NOINLINE BlendBinding BlendState();
	XXMI_TRACKER_NOINLINE DepthStencilBinding DepthStencilState();

private:
	// The tables keep their pointers untyped, so one body of code serves them all.
	// The side data of a slot sits in parallel arrays, written and read with the pointer.
	// A window is in constants of 16 bytes, as XXGetConstantBuffers1 reports it:
	// a buffer bound whole, or an empty slot, is left unknown, since the runtime reports a window of its own for it.
	struct ConstantBufferTable {
		xxmi::PointerTable<kCbSlots> buffers;
		UINT first[kCbSlots] = {};
		UINT num[kCbSlots] = {};
	};

	struct VertexBufferTable {
		xxmi::PointerTable<kVbSlots> buffers;
		UINT stride[kVbSlots] = {};
		UINT offset[kVbSlots] = {};
	};

	struct StageTables {
		xxmi::PointerTable<kSrvSlots> srvs;
		ConstantBufferTable cbs;
		xxmi::PointerTable<kSamplerSlots> samplers;
		xxmi::BoundValue<ShaderBinding> shader;
	};

	void RecordRenderTargetWrites(UINT num, ID3D11RenderTargetView *const *rtvs);

	ID3D11DeviceContext1 *mContext;

	StageTables mStages[kStageCount];
	xxmi::PointerTable<kUavSlots> mComputeUavs;
	xxmi::PointerTable<kUavSlots> mOutputMergerUavs;
	xxmi::PointerTable<kRtvSlots> mRenderTargets;
	xxmi::BoundValue<ID3D11DepthStencilView *> mDepthStencil;
	xxmi::PointerTable<kSoSlots> mStreamOutputTargets;
	xxmi::GpuWriteTargets mGpuWriteTargets;
	VertexBufferTable mVertexBuffers;
	xxmi::BoundValue<IndexBufferBinding> mIndexBuffer;
	xxmi::BoundValue<D3D11_PRIMITIVE_TOPOLOGY> mTopology;
	xxmi::BoundValue<ID3D11InputLayout *> mInputLayout;
	xxmi::BoundValue<ViewportSet> mViewports;
	xxmi::BoundValue<ScissorSet> mScissorRects;
	xxmi::BoundValue<ID3D11RasterizerState *> mRasterizerState;
	xxmi::BoundValue<BlendBinding> mBlend;
	xxmi::BoundValue<DepthStencilBinding> mDepthStencilState;

	// How many UAV slots the device takes, which depends on its feature level.
	// A UAV range past it is dropped by the runtime, so it is never mirrored.
	unsigned mUavCap;

	// Whether something may be bound as an output.
	// That makes a bind of a view or buffer that shares its resource come out unbound; unknown counts as bound.
	bool mOutputsMayBeBound = true;
	bool mBufferOutputsMayBeBound = true;

	// The output tables a bind writes: the others can lose a binding to the same resource.
	enum class OutputKind { ComputeUavs, OutputMerger, StreamOutput };

	void OnOutputBind(OutputKind written, bool views_bound, bool buffers_bound);
	void MarkInputsUnknown();
	void MarkOtherOutputsUnknown(OutputKind written);
};

} // namespace xxmi::d3d11
