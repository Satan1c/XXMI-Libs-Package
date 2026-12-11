#pragma once

#include <d3d11_1.h>

#include <cstring>

#include "../../../Core/BoundSlotTable.h"

// Every tracker read also asks the real context and reports a difference,
// which is how a bind that got past the tracker shows up.
#ifndef XXMI_STATE_TRACKER_VERIFY
#ifdef _DEBUG
#define XXMI_STATE_TRACKER_VERIFY 1
#else
#define XXMI_STATE_TRACKER_VERIFY 0
#endif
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

// The window is in constants of 16 bytes, as XXGetConstantBuffers1 reports it.
// A buffer bound whole, or an empty slot, is left unknown, since the runtime reports a window of its own for it.
struct ConstantBufferBinding {
	ID3D11Buffer *buffer = nullptr;
	UINT first = 0;
	UINT num = 0;

	bool operator==(const ConstantBufferBinding &o) const
	{
		return buffer == o.buffer && first == o.first && num == o.num;
	}
};

struct ShaderBinding {
	ID3D11DeviceChild *shader = nullptr;
	bool has_class_instances = false;

	bool operator==(const ShaderBinding &o) const
	{
		return shader == o.shader && has_class_instances == o.has_class_instances;
	}
};

struct VertexBufferBinding {
	ID3D11Buffer *buffer = nullptr;
	UINT stride = 0;
	UINT offset = 0;

	bool operator==(const VertexBufferBinding &o) const
	{
		return buffer == o.buffer && stride == o.stride && offset == o.offset;
	}
};

struct IndexBufferBinding {
	ID3D11Buffer *buffer = nullptr;
	DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
	UINT offset = 0;

	bool operator==(const IndexBufferBinding &o) const
	{
		return buffer == o.buffer && format == o.format && offset == o.offset;
	}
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

	bool operator==(const DepthStencilBinding &o) const
	{
		return state == o.state && stencil_ref == o.stencil_ref;
	}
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
// (An output bind unbinds the inputs that share its resource.)
class D3D11StateTracker {
public:
	explicit D3D11StateTracker(ID3D11DeviceContext1 *context) : mContext(context) {}
	D3D11StateTracker(const D3D11StateTracker &) = delete;
	D3D11StateTracker &operator=(const D3D11StateTracker &) = delete;

	// For the bind helpers that make the call and record it together:
	ID3D11DeviceContext1 *Context() const { return mContext; }

	// Wrapped and internal binds, recorded after the call that reached D3D:
	// the arguments are the ones the call was made with.
	void RecordShader(Stage stage, ID3D11DeviceChild *shader, UINT num_class_instances);
	void RecordConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer *const *buffers,
			const UINT *cb_first, const UINT *cb_num);
	void RecordShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView *const *views);
	void RecordSamplers(Stage stage, UINT first, UINT num, ID3D11SamplerState *const *samplers);
	void RecordComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView *const *uavs);
	void RecordRenderTargets(UINT num, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv);
	void RecordRenderTargetsAndUavs(UINT num_rtvs, ID3D11RenderTargetView *const *rtvs, ID3D11DepthStencilView *dsv,
			UINT uav_start, UINT num_uavs, ID3D11UnorderedAccessView *const *uavs);
	void RecordStreamOutputTargets(UINT num, ID3D11Buffer *const *buffers);
	void RecordVertexBuffers(UINT first, UINT num, ID3D11Buffer *const *buffers, const UINT *strides, const UINT *offsets);
	void RecordIndexBuffer(ID3D11Buffer *buffer, DXGI_FORMAT format, UINT offset);
	void RecordTopology(D3D11_PRIMITIVE_TOPOLOGY topology);
	void RecordInputLayout(ID3D11InputLayout *layout);
	void RecordViewports(UINT num, const D3D11_VIEWPORT *viewports);
	void RecordScissorRects(UINT num, const D3D11_RECT *rects);
	void RecordRasterizerState(ID3D11RasterizerState *state);
	void RecordBlendState(ID3D11BlendState *state, const FLOAT *factor, UINT sample_mask);
	void RecordDepthStencilState(ID3D11DepthStencilState *state, UINT stencil_ref);

	// ClearState, and a command list that is executed or finished without restoring the state:
	// everything unbound, and known.
	void Reset();

	// For a change the tracker was not told of, or one it cannot predict:
	void MarkAllUnknown();
	void MarkRenderTargetsUnknown();
	void MarkStageUnknown(Stage stage);

	ID3D11DeviceChild *Shader(Stage stage);
	bool HasClassInstances(Stage stage);
	void ConstantBuffers(Stage stage, UINT first, UINT num, ID3D11Buffer **buffers, UINT *cb_first, UINT *cb_num);
	void ShaderResources(Stage stage, UINT first, UINT num, ID3D11ShaderResourceView **views);
	void Samplers(Stage stage, UINT first, UINT num, ID3D11SamplerState **samplers);
	void ComputeUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs);
	void OutputMergerUavs(UINT first, UINT num, ID3D11UnorderedAccessView **uavs);
	void RenderTargets(UINT num, ID3D11RenderTargetView **rtvs);
	ID3D11DepthStencilView *DepthStencil();
	void StreamOutputTargets(UINT num, ID3D11Buffer **buffers);
	void VertexBuffers(UINT first, UINT num, ID3D11Buffer **buffers, UINT *strides, UINT *offsets);
	IndexBufferBinding IndexBuffer();
	D3D11_PRIMITIVE_TOPOLOGY Topology();
	ID3D11InputLayout *InputLayout();
	// Like RSGetViewports and RSGetScissorRects: the count is what is bound, whatever the capacity.
	UINT Viewports(UINT capacity, D3D11_VIEWPORT *viewports);
	UINT ScissorRects(UINT capacity, D3D11_RECT *rects);
	ID3D11RasterizerState *RasterizerState();
	BlendBinding BlendState();
	DepthStencilBinding DepthStencilState();

private:
	struct StageTables {
		xxmi::BoundSlots<ID3D11ShaderResourceView *, kSrvSlots> srvs;
		xxmi::BoundSlots<ConstantBufferBinding, kCbSlots> cbs;
		xxmi::BoundSlots<ID3D11SamplerState *, kSamplerSlots> samplers;
		xxmi::BoundValue<ShaderBinding> shader;
	};

	ID3D11DeviceContext1 *mContext;

	StageTables mStages[kStageCount];
	xxmi::BoundSlots<ID3D11UnorderedAccessView *, kUavSlots> mComputeUavs;
	xxmi::BoundSlots<ID3D11UnorderedAccessView *, kUavSlots> mOutputMergerUavs;
	xxmi::BoundSlots<ID3D11RenderTargetView *, kRtvSlots> mRenderTargets;
	xxmi::BoundValue<ID3D11DepthStencilView *> mDepthStencil;
	xxmi::BoundSlots<ID3D11Buffer *, kSoSlots> mStreamOutputTargets;
	xxmi::BoundSlots<VertexBufferBinding, kVbSlots> mVertexBuffers;
	xxmi::BoundValue<IndexBufferBinding> mIndexBuffer;
	xxmi::BoundValue<D3D11_PRIMITIVE_TOPOLOGY> mTopology;
	xxmi::BoundValue<ID3D11InputLayout *> mInputLayout;
	xxmi::BoundValue<ViewportSet> mViewports;
	xxmi::BoundValue<ScissorSet> mScissorRects;
	xxmi::BoundValue<ID3D11RasterizerState *> mRasterizerState;
	xxmi::BoundValue<BlendBinding> mBlend;
	xxmi::BoundValue<DepthStencilBinding> mDepthStencilState;

	// Whether something may be bound as an output.
	// That makes a bind of a view or buffer that shares its resource come out unbound; unknown counts as bound.
	bool mOutputsMayBeBound = true;
	bool mBufferOutputsMayBeBound = true;

	void OnOutputBind(bool views_bound, bool buffers_bound);
	void MarkInputsUnknown();
};

} // namespace xxmi::d3d11
