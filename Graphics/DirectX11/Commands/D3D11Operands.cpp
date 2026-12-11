#include "D3D11Operands.h"
#include "../D3D11Context.h"
#include "../D3D11Device.h"
#include "../globals.h"

#include <algorithm>
#include <cmath>

using namespace xxmi;

namespace {

template <float (*Read)(CommandListState &)>
class StateReadOperand final : public D3D11StateOperand<StateReadOperand<Read>> {
public:
	float read(CommandListState &state) { return Read(state); }
};

template <typename Node>
void add_keyword_node(OperandRegistry &registry, const wchar_t *name)
{
	registry.add_keyword(name, [] { return std::make_shared<Node>(); });
}

template <float (*Read)(CommandListState &)>
void add_state_keyword(OperandRegistry &registry, const wchar_t *name)
{
	add_keyword_node<StateReadOperand<Read>>(registry, name);
}

float read_rt_width(CommandListState &state)
{
	ProcessParamRTSize(&state);
	return state.rt_width;
}

float read_rt_height(CommandListState &state)
{
	ProcessParamRTSize(&state);
	return state.rt_height;
}

float read_window_width(CommandListState &state)
{
	return HeuristicGetWindowWidth(&state);
}

float read_window_height(CommandListState &state)
{
	return HeuristicGetWindowHeight(&state);
}

template <auto Member>
float read_call_info(CommandListState &state)
{
	if (!state.call_info)
		return 0;

	return (float)(state.call_info->*Member);
}

float read_cursor_visible(CommandListState &state)
{
	UpdateCursorInfo(&state);
	return !!(state.cursor_info.flags & CURSOR_SHOWING);
}

float read_cursor_screen_x(CommandListState &state)
{
	UpdateCursorInfo(&state);
	return (float)state.cursor_info.ptScreenPos.x;
}

float read_cursor_screen_y(CommandListState &state)
{
	UpdateCursorInfo(&state);
	return (float)state.cursor_info.ptScreenPos.y;
}

float read_cursor_window_x(CommandListState &state)
{
	UpdateCursorInfo(&state);
	return (float)state.cursor_window_coords.x;
}

float read_cursor_window_y(CommandListState &state)
{
	UpdateCursorInfo(&state);
	return (float)state.cursor_window_coords.y;
}

float read_cursor_x(CommandListState &state)
{
	UpdateCursorInfo(&state);
	float window_width = HeuristicGetWindowWidth(&state);

	// Try to get cursor X from cursor_window_coords
	float fret = (float)state.cursor_window_coords.x / window_width;
	if (abs(fret) > 0.000001)
		return fret;

	// Fallback to CURSOR_SCREEN_X
	fret = (float)state.cursor_info.ptScreenPos.x / window_width;
	if (abs(fret) > 0.000001)
		return fret;

	// All methods failed, return zero
	return 0;
}

float read_cursor_y(CommandListState &state)
{
	UpdateCursorInfo(&state);
	float window_height = HeuristicGetWindowHeight(&state);

	// Try to get cursor Y from cursor_window_coords
	float fret = (float)state.cursor_window_coords.y / window_height;
	if (abs(fret) > 0.000001)
		return fret;

	// Fallback to CURSOR_SCREEN_Y
	fret = (float)state.cursor_info.ptScreenPos.y / window_height;
	if (abs(fret) > 0.000001)
		return fret;

	// All methods failed, return zero
	return 0;
}

float read_cursor_hotspot_x(CommandListState &state)
{
	UpdateCursorInfoEx(&state);
	return (float)state.cursor_info_ex.xHotspot;
}

float read_cursor_hotspot_y(CommandListState &state)
{
	UpdateCursorInfoEx(&state);
	return (float)state.cursor_info_ex.yHotspot;
}

float read_draw_number(CommandListState &state)
{
	return (float)state.mContext->GetDrawNumber();
}

float read_dispatch_number(CommandListState &state)
{
	return (float)state.mContext->GetDispatchNumber();
}

template <LONG RECT::*Side>
class ScissorOperand final : public D3D11StateOperand<ScissorOperand<Side>> {
public:
	unsigned index;

	explicit ScissorOperand(unsigned index) : index(index) {}

	float read(CommandListState &state)
	{
		UpdateScissorInfo(&state);
		return (float)(state.scissor_rects[index].*Side);
	}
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

std::shared_ptr<OperandNode> make_scissor(const wchar_t *side, unsigned index)
{
	if (!wcscmp(side, L"left"))
		return std::make_shared<ScissorOperand<&RECT::left>>(index);
	if (!wcscmp(side, L"top"))
		return std::make_shared<ScissorOperand<&RECT::top>>(index);
	if (!wcscmp(side, L"right"))
		return std::make_shared<ScissorOperand<&RECT::right>>(index);
	if (!wcscmp(side, L"bottom"))
		return std::make_shared<ScissorOperand<&RECT::bottom>>(index);

	return nullptr;
}

// Matches the indexed form, e.g. `scissor0_top`:
// the unindexed `scissor_top` is a plain keyword.
std::shared_ptr<OperandNode> resolve_scissor(const std::wstring &token, const OperandContext &)
{
	unsigned index = 0;
	int side_start = 0;
	int ret = swscanf_s(token.c_str(), L"scissor%u_%n", &index, &side_start);

	if (ret != 1 || index >= D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE)
		return nullptr;

	return make_scissor(token.c_str() + side_start, index);
}

std::shared_ptr<OperandNode> make_constant(float value)
{
	return std::make_shared<ConstantNode>(value);
}

// The keywords that stand for a constant picked by a suffix:
// `dxgi_format_*` and `d3d11_bind_*`.
std::shared_ptr<OperandNode> resolve_constant_keyword(const std::wstring &token, const OperandContext &)
{
	if (token.size() >= 14 && !wcsncmp(token.c_str(), L"dxgi_format_", 12)) {
		float format = (float)ParseFormatString(token.c_str(), false);
		if (format == -1.0f)
			return nullptr;

		return make_constant(format);
	}

	if (token.size() >= 18 && !wcsncmp(token.c_str(), L"d3d11_bind_", 11)) {
		CustomResourceBindFlags flags = lookup_enum_val<const wchar_t *, CustomResourceBindFlags>(
			CustomResourceBindFlagNames, token.c_str() + 11, CustomResourceBindFlags::INVALID);

		if (flags == CustomResourceBindFlags::INVALID)
			return nullptr;

		return make_constant((float)flags);
	}

	return nullptr;
}

void register_resolvers(OperandRegistry &registry)
{
	registry.add_resolver(OperandStage::Slot, resolve_slot);
	registry.add_resolver(OperandStage::IniParam, resolve_ini_param);
	registry.add_resolver(OperandStage::Keyword, resolve_constant_keyword);
	registry.add_resolver(OperandStage::Scissor, resolve_scissor);
	registry.add_resolver(OperandStage::Target, resolve_target);
	registry.add_resolver(OperandStage::Filter, resolve_resource_filter);
	registry.add_resolver(OperandStage::Shader, resolve_shader);
}

void register_draw_keywords(OperandRegistry &registry)
{
	add_state_keyword<read_call_info<&DrawMetadata::VertexCount>>(registry, L"vertex_count");
	add_state_keyword<read_call_info<&DrawMetadata::IndexCount>>(registry, L"index_count");
	add_state_keyword<read_call_info<&DrawMetadata::InstanceCount>>(registry, L"instance_count");
	add_state_keyword<read_call_info<&DrawMetadata::FirstVertex>>(registry, L"first_vertex");
	add_state_keyword<read_call_info<&DrawMetadata::FirstIndex>>(registry, L"first_index");
	add_state_keyword<read_call_info<&DrawMetadata::FirstInstance>>(registry, L"first_instance");
	add_state_keyword<read_call_info<&DrawMetadata::ThreadGroupCountX>>(registry, L"thread_group_count_x");
	add_state_keyword<read_call_info<&DrawMetadata::ThreadGroupCountY>>(registry, L"thread_group_count_y");
	add_state_keyword<read_call_info<&DrawMetadata::ThreadGroupCountZ>>(registry, L"thread_group_count_z");
	add_state_keyword<read_call_info<&DrawMetadata::args_offset>>(registry, L"indirect_offset");
	add_state_keyword<read_call_info<&DrawMetadata::type>>(registry, L"draw_type");
	add_state_keyword<read_draw_number>(registry, L"draw_number");
	add_state_keyword<read_dispatch_number>(registry, L"dispatch_number");
}

void register_window_keywords(OperandRegistry &registry)
{
	add_state_keyword<read_rt_width>(registry, L"rt_width");
	add_state_keyword<read_rt_height>(registry, L"rt_height");
	add_state_keyword<read_window_width>(registry, L"window_width");
	add_state_keyword<read_window_height>(registry, L"window_height");
	add_keyword_node<EffectiveDpiOperand>(registry, L"effective_dpi");
}

void register_cursor_keywords(OperandRegistry &registry)
{
	add_state_keyword<read_cursor_visible>(registry, L"cursor_showing");
	add_state_keyword<read_cursor_screen_x>(registry, L"cursor_screen_x");
	add_state_keyword<read_cursor_screen_y>(registry, L"cursor_screen_y");
	add_state_keyword<read_cursor_window_x>(registry, L"cursor_window_x");
	add_state_keyword<read_cursor_window_y>(registry, L"cursor_window_y");
	add_state_keyword<read_cursor_x>(registry, L"cursor_x");
	add_state_keyword<read_cursor_y>(registry, L"cursor_y");
	add_state_keyword<read_cursor_hotspot_x>(registry, L"cursor_hotspot_x");
	add_state_keyword<read_cursor_hotspot_y>(registry, L"cursor_hotspot_y");
}

// Without an index these read scissor rectangle 0.
void register_scissor_keywords(OperandRegistry &registry)
{
	registry.add_keyword(L"scissor_left", [] { return std::make_shared<ScissorOperand<&RECT::left>>(0); });
	registry.add_keyword(L"scissor_top", [] { return std::make_shared<ScissorOperand<&RECT::top>>(0); });
	registry.add_keyword(L"scissor_right", [] { return std::make_shared<ScissorOperand<&RECT::right>>(0); });
	registry.add_keyword(L"scissor_bottom", [] { return std::make_shared<ScissorOperand<&RECT::bottom>>(0); });
}

}

void RegisterD3D11Operands(OperandRegistry &registry)
{
	register_resolvers(registry);
	register_draw_keywords(registry);
	register_window_keywords(registry);
	register_cursor_keywords(registry);
	register_scissor_keywords(registry);

	add_keyword_node<ResourceFilterOperand>(registry, L"resource_filter");
}
