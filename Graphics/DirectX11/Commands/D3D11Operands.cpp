#include "D3D11Operands.h"
#include "../D3D11Context.h"
#include "../D3D11Device.h"
#include "../globals.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <string_view>

using namespace xxmi;

namespace {

// Every switch over a kind enum covers it: reaching this is a bug, so no default hides new enumerators.
void unknown_kind(const char *what)
{
	LogOverlay(LOG_DIRE, "BUG: Unknown %s kind\n", what);
	assert(false);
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

float read_call_info(CommandListState &state, uint32_t DrawMetadata::*member)
{
	if (!state.call_info)
		return 0;

	return (float)(state.call_info->*member);
}

float read_draw_type(CommandListState &state)
{
	if (!state.call_info)
		return 0;

	return (float)state.call_info->type;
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

enum class ScissorSide : uint32_t { Left, Top, Right, Bottom };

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
			return read_draw_type(state);
		case StateKind::DrawNumber:
			return read_draw_number(state);
		case StateKind::DispatchNumber:
			return read_dispatch_number(state);
		case StateKind::RtWidth:
			return read_rt_width(state);
		case StateKind::RtHeight:
			return read_rt_height(state);
		case StateKind::WindowWidth:
			return read_window_width(state);
		case StateKind::WindowHeight:
			return read_window_height(state);
		case StateKind::CursorVisible:
			return read_cursor_visible(state);
		case StateKind::CursorScreenX:
			return read_cursor_screen_x(state);
		case StateKind::CursorScreenY:
			return read_cursor_screen_y(state);
		case StateKind::CursorWindowX:
			return read_cursor_window_x(state);
		case StateKind::CursorWindowY:
			return read_cursor_window_y(state);
		case StateKind::CursorX:
			return read_cursor_x(state);
		case StateKind::CursorY:
			return read_cursor_y(state);
		case StateKind::CursorHotspotX:
			return read_cursor_hotspot_x(state);
		case StateKind::CursorHotspotY:
			return read_cursor_hotspot_y(state);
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

struct ScissorSideName {
	const wchar_t *name;
	ScissorSide side;
};

constexpr ScissorSideName scissor_side_names[] = {
	{L"left", ScissorSide::Left},
	{L"top", ScissorSide::Top},
	{L"right", ScissorSide::Right},
	{L"bottom", ScissorSide::Bottom},
};

std::shared_ptr<OperandNode> make_scissor(const wchar_t *side, unsigned index)
{
	for (const ScissorSideName &entry : scissor_side_names) {
		if (!wcscmp(side, entry.name))
			return std::make_shared<ScissorOperand>(entry.side, index);
	}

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

constexpr std::wstring_view dxgi_format_prefix = L"dxgi_format_";
constexpr std::wstring_view d3d11_bind_prefix = L"d3d11_bind_";

// The shortest suffix each prefix is followed by in a valid keyword.
constexpr size_t dxgi_format_min_suffix = 2;
constexpr size_t d3d11_bind_min_suffix = 7;

bool has_keyword_prefix(const std::wstring &token, std::wstring_view prefix, size_t min_suffix)
{
	return token.size() >= prefix.size() + min_suffix && !token.compare(0, prefix.size(), prefix);
}

// The keywords that stand for a constant picked by a suffix:
// `dxgi_format_*` and `d3d11_bind_*`.
std::shared_ptr<OperandNode> resolve_constant_keyword(const std::wstring &token, const OperandContext &)
{
	if (has_keyword_prefix(token, dxgi_format_prefix, dxgi_format_min_suffix)) {
		float format = (float)ParseFormatString(token.c_str(), false);
		if (format == -1.0f)
			return nullptr;

		return make_constant(format);
	}

	if (has_keyword_prefix(token, d3d11_bind_prefix, d3d11_bind_min_suffix)) {
		CustomResourceBindFlags flags = lookup_enum_val<const wchar_t *, CustomResourceBindFlags>(
			CustomResourceBindFlagNames, token.c_str() + d3d11_bind_prefix.size(), CustomResourceBindFlags::INVALID);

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

constexpr KeywordRow<StateKind> state_keywords[] = {
	{L"vertex_count", StateKind::VertexCount, 6},
	{L"index_count", StateKind::IndexCount, 7},
	{L"instance_count", StateKind::InstanceCount, 8},
	{L"first_vertex", StateKind::FirstVertex, 9},
	{L"first_index", StateKind::FirstIndex, 10},
	{L"first_instance", StateKind::FirstInstance, 11},
	{L"thread_group_count_x", StateKind::ThreadGroupCountX, 12},
	{L"thread_group_count_y", StateKind::ThreadGroupCountY, 13},
	{L"thread_group_count_z", StateKind::ThreadGroupCountZ, 14},
	{L"indirect_offset", StateKind::IndirectOffset, 15},
	{L"draw_type", StateKind::DrawType, 16},
	{L"draw_number", StateKind::DrawNumber, 38},
	{L"dispatch_number", StateKind::DispatchNumber, 39},
	{L"rt_width", StateKind::RtWidth, 0},
	{L"rt_height", StateKind::RtHeight, 1},
	{L"window_width", StateKind::WindowWidth, 4},
	{L"window_height", StateKind::WindowHeight, 5},
	{L"cursor_showing", StateKind::CursorVisible, 17},
	{L"cursor_screen_x", StateKind::CursorScreenX, 18},
	{L"cursor_screen_y", StateKind::CursorScreenY, 19},
	{L"cursor_window_x", StateKind::CursorWindowX, 20},
	{L"cursor_window_y", StateKind::CursorWindowY, 21},
	{L"cursor_x", StateKind::CursorX, 22},
	{L"cursor_y", StateKind::CursorY, 23},
	{L"cursor_hotspot_x", StateKind::CursorHotspotX, 24},
	{L"cursor_hotspot_y", StateKind::CursorHotspotY, 25},
};

// Without an index these read scissor rectangle 0.
constexpr KeywordRow<ScissorSide> scissor_keywords[] = {
	{L"scissor_left", ScissorSide::Left, 27},
	{L"scissor_top", ScissorSide::Top, 28},
	{L"scissor_right", ScissorSide::Right, 29},
	{L"scissor_bottom", ScissorSide::Bottom, 30},
};

// The keywords that need neither the command list state nor a plain read of it.
enum class StandaloneKind : uint32_t { EffectiveDpi, ResourceFilter };

constexpr KeywordRow<StandaloneKind> standalone_keywords[] = {
	{L"effective_dpi", StandaloneKind::EffectiveDpi, 33},
	{L"resource_filter", StandaloneKind::ResourceFilter, 42},
};

std::shared_ptr<OperandNode> make_state_read(uint32_t kind, uint32_t)
{
	return std::make_shared<StateReadOperand>(static_cast<StateKind>(kind));
}

std::shared_ptr<OperandNode> make_scissor_keyword(uint32_t kind, uint32_t index)
{
	return std::make_shared<ScissorOperand>(static_cast<ScissorSide>(kind), index);
}

std::shared_ptr<OperandNode> make_standalone(uint32_t kind, uint32_t)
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
