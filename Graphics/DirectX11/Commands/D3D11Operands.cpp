#include "D3D11Operands.h"
#include "D3D11CursorState.h"
#include "SoundOperand.h"
#include "../../../Script/Commands/OperandTokenParse.h"
#include "../D3D11Context.h"
#include "../D3D11Device.h"
#include "../globals.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <string_view>

using namespace xxmi;

#pragma region StateReadHelpers

void ProcessParamRTSize(CommandListState *state)
{
	D3D11_RENDER_TARGET_VIEW_DESC view_desc;
	D3D11_TEXTURE2D_DESC res_desc;
	ID3D11RenderTargetView *view = nullptr;
	ID3D11Resource *res = nullptr;
	ID3D11Texture2D *tex = nullptr;

	if (state->rt_width != -1)
		return;

	state->mContext->mTracker.RenderTargets(1, &view);
	if (!view)
		return;

	view->AddRef();

	view->GetDesc(&view_desc);

	if (view_desc.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2D &&
	    view_desc.ViewDimension != D3D11_RTV_DIMENSION_TEXTURE2DMS)
		goto out_release_view;

	view->GetResource(&res);
	if (!res)
		goto out_release_view;

	tex = (ID3D11Texture2D *)res;
	tex->GetDesc(&res_desc);

	state->rt_width = (float)res_desc.Width;
	state->rt_height = (float)res_desc.Height;

	tex->Release();
out_release_view:
	view->Release();
}

void UpdateScissorInfo(CommandListState *state)
{
	UINT num = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;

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
			return texture_filter_target.TextureFilterIndex(state);

		case ResourceCopyTargetEvaluationMode::VARIABLE:
			return texture_filter_target.GetPoolVariable(state, false)->fval;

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

		case ResourceCopyTargetEvaluationMode::RESOURCE_BIND_FLAGS:
			return (float)texture_filter_target.GetResourceBindFlags(state);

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
			CustomResource* custom_resource = texture_filter_target.GetCustomResource(state);
			if (custom_resource != nullptr)
				return (float)custom_resource->source_stride;
			else
				// Return -1 for ResourceCopyTarget with non-custom resource
				return -1.0f;
		}

		case ResourceCopyTargetEvaluationMode::POOL_INDEX:
		{
			CustomResource* custom_resource = texture_filter_target.GetCustomResource(state);
			if (custom_resource != nullptr)
				// Return X for ResourceCopyTarget with custom resource from pool
				//   * X in range [0, texture_filter_target.custom_resource_pool->resources.size() - 1]
				// Return -1 for ResourceCopyTarget with pool template resource
				// Return -2 for ResourceCopyTarget with regular custom resource
				return (float)custom_resource->pool_index;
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
				return (float)texture_filter_target.custom_resource_pool->GetPoolSize();
			else
				return -1.0f;

		default:
			return 0.0f;
	}
}

float ProcessShaderFilter(CommandListState *state, ShaderTarget &shader_target)
{
	xxmi::d3d11::D3D11Context *mContext = state->mContext;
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

	ShaderMap::iterator shader_it = lookup_shader_hash(shader);

	if (shader_it == G->shaders_d3d11.mShaders.end())
		return 0.0;

	if (shader_target.evaluation_mode == ShaderTargetEvaluationMode::SHADER)
	{
		ShaderOverrideMap::iterator override = lookup_shaderoverride(shader_it->second);
		if (override == G->shaders_d3d11.mShaderOverrideMap.end())
			return 0.0;  // Positive zero means shader bound with no ShaderOverride.

		if (override->second.filter_index != FLT_MAX)
			return override->second.filter_index;

		return 1.0;  // Matched ShaderOverride / ShaderRegex, but no filter_index.
	}

	//LogDebug("ShaderTarget Member Evaluation hash=%016I64x\n", shader_it->second);

	auto it = G->shaders_d3d11.mShaderBindingsCache.find(shader_it->second);
	if (it == G->shaders_d3d11.mShaderBindingsCache.end()) {
		assert(false);
		return 0.0;  // Safety check, should never happen;
	}

	UINT slot_id = (UINT)shader_target.member_args[0].GetValue(state);

	switch (shader_target.evaluation_mode)
	{
	case ShaderTargetEvaluationMode::DCL_CB_TYPE:
	{
		ShaderConstantBuffer& cb = it->second.constant_buffers[slot_id];

		return (float)cb.type;
	}
	case ShaderTargetEvaluationMode::DCL_CB_SIZE:
	{
		ShaderConstantBuffer& cb = it->second.constant_buffers[slot_id];

		if (cb.type == ShaderConstantBufferType::NONE)
			return -1.0;  // Negative one means CB is not declared for this slot.

		return (float)cb.size;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_TYPE:
	{
		ShaderResource& t = it->second.resources[slot_id];

		return (float)t.type;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_STRIDE:
	{
		ShaderResource& t = it->second.resources[slot_id];

		if (t.type == ShaderResourceType::NONE)
			return -1.0;  // Negative one means SRV is not declared for this slot.

		return (float)t.stride;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_DIMENSION:
	{
		ShaderResource& t = it->second.resources[slot_id];

		if (t.type == ShaderResourceType::NONE)
			return -1.0;  // Negative one means SRV is not declared for this slot.

		return (float)t.dimension;
	}
	case ShaderTargetEvaluationMode::DCL_CB_SLOT_COUNT:
	{
		return (float)it->second.constant_buffer_slots.count;
	}
	case ShaderTargetEvaluationMode::DCL_CB_FIRST_SLOT:
	{
		const auto& range = it->second.constant_buffer_slots;
		return range.count ? (float)range.first : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_CB_LAST_SLOT:
	{
		const auto& range = it->second.constant_buffer_slots;
		return range.count ? (float)range.last : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_SLOT_COUNT:
	{
		return (float)it->second.resource_slots.count;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_FIRST_SLOT:
	{
		const auto& range = it->second.resource_slots;
		return range.count ? (float)range.first : -1.0f;
	}
	case ShaderTargetEvaluationMode::DCL_SRV_LAST_SLOT:
	{
		const auto& range = it->second.resource_slots;
		return range.count ? (float)range.last : -1.0f;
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
		return (float)(DXGI_FORMAT)resource_filter->match_format;

	case ResourceFilterTargetEvaluationMode::CONFIDENCE:
		return (float)resource_filter->match_confidence;
	}

	return 0.0f;
}

#pragma endregion StateReadHelpers


namespace {

// Every switch over a kind enum covers it: reaching this is a bug, so no default hides new enumerators.
void unknown_kind(const char *what)
{
	LogOverlay(LOG_DIRE, "BUG: Unknown %s kind\n", what);
	assert(false);
}

float read_call_info(CommandListState &state, uint32_t DrawMetadata::*member)
{
	if (!state.call_info)
		return 0;

	return (float)(state.call_info->*member);
}

enum class CursorAxis { X, Y };

// The cursor as a fraction of the window, from the window position or else the screen position.
float read_cursor_fraction(CommandListState &state, CursorAxis axis)
{
	UpdateCursorInfo(&state);

	const bool is_x = axis == CursorAxis::X;
	const float window_size = is_x ? HeuristicGetWindowWidth(&state) : HeuristicGetWindowHeight(&state);
	const LONG window_position = is_x ? state.cursor_window_coords.x : state.cursor_window_coords.y;
	const LONG screen_position = is_x ? state.cursor_info.ptScreenPos.x : state.cursor_info.ptScreenPos.y;

	for (LONG position : {window_position, screen_position}) {
		float fraction = (float)position / window_size;
		if (std::abs(fraction) > 0.000001)
			return fraction;
	}

	// All methods failed, return zero
	return 0;
}

class ScissorOperand final : public D3D11StateOperand<ScissorOperand> {
public:
	ScissorOperand(ScissorSide side, unsigned index) : side(side), index(index) {}

	float read(CommandListState &state)
	{
		UpdateScissorInfo(&state);
		const RECT &rect = state.scissor_rects[index];

		switch (side) {
		case ScissorSide::Left:
			return (float)rect.left;
		case ScissorSide::Top:
			return (float)rect.top;
		case ScissorSide::Right:
			return (float)rect.right;
		case ScissorSide::Bottom:
			return (float)rect.bottom;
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
	explicit StateReadOperand(StateKind kind) : kind(kind) {}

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
			return state.call_info ? (float)state.call_info->type : 0;
		case StateKind::DrawNumber:
			return (float)state.mContext->GetDrawNumber();
		case StateKind::DispatchNumber:
			return (float)state.mContext->GetDispatchNumber();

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
			return (float)state.cursor_info.ptScreenPos.x;
		case StateKind::CursorScreenY:
			UpdateCursorInfo(&state);
			return (float)state.cursor_info.ptScreenPos.y;
		case StateKind::CursorWindowX:
			UpdateCursorInfo(&state);
			return (float)state.cursor_window_coords.x;
		case StateKind::CursorWindowY:
			UpdateCursorInfo(&state);
			return (float)state.cursor_window_coords.y;
		case StateKind::CursorX:
			return read_cursor_fraction(state, CursorAxis::X);
		case StateKind::CursorY:
			return read_cursor_fraction(state, CursorAxis::Y);
		case StateKind::CursorHotspotX:
			UpdateCursorInfoEx(&state);
			return (float)state.cursor_info_ex.xHotspot;
		case StateKind::CursorHotspotY:
			UpdateCursorInfoEx(&state);
			return (float)state.cursor_info_ex.yHotspot;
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

std::shared_ptr<OperandNode> resolve_slot(const std::wstring &token, const OperandContext &context)
{
	auto node = std::make_shared<TextureOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope, false))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_target(const std::wstring &token, const OperandContext &context)
{
	auto node = std::make_shared<TextureOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_shader(const std::wstring &token, const OperandContext &context)
{
	auto node = std::make_shared<ShaderOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_resource_filter(const std::wstring &token, const OperandContext &context)
{
	auto node = std::make_shared<ResourceFilterOperand>();

	if (!node->target.ParseTarget(token.c_str(), true, context.ini_namespace, context.scope))
		return nullptr;

	return node;
}

std::shared_ptr<OperandNode> resolve_ini_param(const std::wstring &token, const OperandContext &)
{
	xxmi::core::IniParamRef param(0, xxmi::core::IniParamComponent::Type::X);

	if (!xxmi::core::ParseIniParamName(token.c_str(), &param))
		return nullptr;

	// Reserve space in IniParams for this variable:
	G->config.iniParamsReserved = std::max(G->config.iniParamsReserved, param.idx + 1);

	return std::make_shared<IniParamOperand>(param);
}

std::shared_ptr<OperandNode> make_constant(float value)
{
	return std::make_shared<ConstantNode>(value);
}

// `scissor0_top`; the unindexed `scissor_top` is a plain keyword.
std::shared_ptr<OperandNode> resolve_scissor(const std::wstring &token, const OperandContext &)
{
	ScissorToken scissor;

	if (!ParseScissorToken(token, D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE, &scissor))
		return nullptr;

	return std::make_shared<ScissorOperand>(scissor.side, scissor.index);
}

std::shared_ptr<OperandNode> resolve_constant_keyword(const std::wstring &token, const OperandContext &)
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

std::shared_ptr<OperandNode> make_state_read(uint32_t kind)
{
	return std::make_shared<StateReadOperand>(static_cast<StateKind>(kind));
}

std::shared_ptr<OperandNode> make_scissor_keyword(uint32_t kind)
{
	return std::make_shared<ScissorOperand>(static_cast<ScissorSide>(kind), 0);
}

std::shared_ptr<OperandNode> make_standalone(uint32_t kind)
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
