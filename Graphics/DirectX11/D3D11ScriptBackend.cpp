#include "Platform/Windows/Os/lock.h"

#include "Graphics/DirectX11/D3D11ScriptBackend.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Graphics/DirectX11/Commands/SectionGates.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Core/Expressions/Expressions.h"
#include "Core/Runtime/ScriptRuntime.h"

#include <algorithm>
#include <cassert>
#include <cstdarg>

// Command lists and commands register themselves in the profiling sets the first time they run in a collection window.
// The generation counter lets them notice a new window from a cheap compare,
// instead of a set insert on every execution,
// which at thousands of executions per frame was a measurable chunk of the "Command lists total" it reports:
static unsigned profiling_generation = 1;

void clear_command_list_profiling()
{
	command_lists_profiling.clear();
	command_lists_cmd_profiling.clear();
	profiling_generation++;
}

namespace {

class D3D11ScriptObserver final : public xxmi::ScriptRunObserver {
public:
	void RecursionLimit(const CommandList &program) override;
	void BeginBlock(const xxmi::ExecutionContext &context) override;
	void EndBlock(const xxmi::ExecutionContext &context) override;
	void BeginProgram(CommandList &program, xxmi::ExecutionContext &context, xxmi::ScriptRunTiming &timing) override;
	void EndProgram(CommandList &program, xxmi::ExecutionContext &context, const xxmi::ScriptRunTiming &timing) override;
	void BeginCommand(CommandListCommand &command, xxmi::ScriptRunTiming &timing) override;
	void EndCommand(CommandListCommand &command, const xxmi::ExecutionContext &context, const xxmi::ScriptRunTiming &timing) override;
	bool ProfileCommands() const override;
};

bool D3D11ScriptObserver::ProfileCommands() const
{
	return Profiling::mode == Profiling::Mode::TOP_COMMANDS;
}

void D3D11ScriptObserver::RecursionLimit(const CommandList &program)
{
	LogOverlayW(LOG_WARNING, L"Command list recursion limit exceeded! Circular reference?\n - [%ls]\n", program.ini_section.c_str());
}

void D3D11ScriptObserver::BeginBlock(const xxmi::ExecutionContext &context)
{
	const auto *state = static_cast<const CommandListState*>(&context);
	COMMAND_LIST_LOG(state, "%s {\n", state->post ? "post" : "pre");
}

void D3D11ScriptObserver::EndBlock(const xxmi::ExecutionContext &context)
{
	const auto *state = static_cast<const CommandListState*>(&context);
	COMMAND_LIST_LOG(state, "}\n");
}

void D3D11ScriptObserver::BeginProgram(CommandList &program, xxmi::ExecutionContext &context, xxmi::ScriptRunTiming &timing)
{
	auto *state = static_cast<CommandListState*>(&context);
	if ((Profiling::mode != Profiling::Mode::SUMMARY)
	 && (Profiling::mode != Profiling::Mode::TOP_COMMAND_LISTS))
		return;

	if (program.profiling_generation != profiling_generation) {
		program.profiling_generation = profiling_generation;
		command_lists_profiling.insert(&program);
		program.time_spent_inclusive = 0;
		program.time_spent_exclusive = 0;
		program.executions = 0;
	}

	timing.saved_recursive_time = state->profiling_time_recursive;
	state->profiling_time_recursive = 0;

	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	timing.list_start_time = now.QuadPart;
}

void D3D11ScriptObserver::EndProgram(CommandList &program, xxmi::ExecutionContext &context, const xxmi::ScriptRunTiming &timing)
{
	auto *state = static_cast<CommandListState*>(&context);
	LARGE_INTEGER list_end_time;

	if ((Profiling::mode != Profiling::Mode::SUMMARY)
	 && (Profiling::mode != Profiling::Mode::TOP_COMMAND_LISTS))
		return;

	QueryPerformanceCounter(&list_end_time);
	const auto duration = list_end_time.QuadPart - timing.list_start_time;
	program.time_spent_inclusive += duration;
	program.time_spent_exclusive += duration - state->profiling_time_recursive;
	program.executions++;
	state->profiling_time_recursive = timing.saved_recursive_time + duration;
}

void D3D11ScriptObserver::BeginCommand(CommandListCommand &command, xxmi::ScriptRunTiming &timing)
{
	if (command.profiling_generation != profiling_generation) {
		command.profiling_generation = profiling_generation;
		command_lists_cmd_profiling.insert(&command);
		command.pre_time_spent = 0;
		command.post_time_spent = 0;
		command.pre_executions = 0;
		command.post_executions = 0;
	}

	LARGE_INTEGER now;
	QueryPerformanceCounter(&now);
	timing.cmd_start_time = now.QuadPart;
}

void D3D11ScriptObserver::EndCommand(CommandListCommand &command, const xxmi::ExecutionContext &context, const xxmi::ScriptRunTiming &timing)
{
	LARGE_INTEGER end_time;

	QueryPerformanceCounter(&end_time);
	if (context.post) {
		command.post_time_spent += end_time.QuadPart - timing.cmd_start_time;
		command.post_executions++;
	} else {
		command.pre_time_spent += end_time.QuadPart - timing.cmd_start_time;
		command.pre_executions++;
	}
}

}

xxmi::ScriptRunObserver *xxmi::ScriptObserver()
{
	static D3D11ScriptObserver observer;
	return &observer;
}

float *xxmi::IniParamSlot(const std::size_t slot)
{
	return &reinterpret_cast<float*>(G->config_d3d11.iniParams.data())[slot];
}

static_assert(xxmi::MAX_INI_PARAM_ROWS == D3D11_REQ_TEXTURE1D_U_DIMENSION);

std::size_t xxmi::IniParamRows()
{
	return G->config_d3d11.iniParams.size();
}

void xxmi::LogOverlayWarning(const std::wstring &message)
{
	LogOverlayW(LOG_WARNING, L"%ls", message.c_str());
}

std::uint64_t xxmi::MonotonicMs()
{
	return GetTickCount64();
}

xxmi::d3d11::D3D11Device *xxmi::d3d11::RequireDispatchDevice(const char *caller)
{
	D3D11Device *device = DispatchDeviceScope::Current();

	if (!device) {
		LogOverlay(LOG_DIRE, "BUG: %s called with no dispatch device\n", caller);
		assert(device);
	}

	return device;
}

void xxmi::RunOverrideProgram(ScriptProgram &program, const bool post, xxmi::PreSkips &pre_skips)
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);

	if (!device)
		return;

	RunCommandList(device, device->GetD3D11Context(), &program, nullptr, post,
		xxmi::GraphicsEventType::Standalone, &pre_skips);
}

void xxmi::UploadIniParams()
{
	xxmi::d3d11::D3D11Device *device = xxmi::d3d11::RequireDispatchDevice(__func__);
	if (!device)
		return;

	ID3D11DeviceContext1 *real_context = device->GetPassThroughOrigContext1();
	D3D11_MAPPED_SUBRESOURCE mapped_resource;

	if (!device->mIniTexture)
		return;

	real_context->Map(device->mIniTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped_resource);
	memcpy(mapped_resource.pData, G->config_d3d11.iniParams.data(), sizeof(xxmi::core::Float4) * G->config_d3d11.iniParams.size());
	real_context->Unmap(device->mIniTexture, 0);
	Profiling::iniparams_updates++;
}

void xxmi::LogInfoMessage(const char *format, ...)
{
	va_list args;

	if (gLogVerbosity < LogVerbosity::INFO)
		return;

	va_start(args, format);
	vfprintf(LogFile, format, args);
	va_end(args);
}

void xxmi::LogDebugMessage(const char *format, ...)
{
	va_list args;

	if (gLogVerbosity < LogVerbosity::DEBUG)
		return;

	va_start(args, format);
	vfprintf(LogFile, format, args);
	va_end(args);
}

void RunD3D11Script(CommandList *command_list, CommandListState *state, const bool recursive)
{
	xxmi::RunScriptProgram(*command_list, *state, recursive, xxmi::ScriptObserver());
}

static void RealignInputLayoutOffsets(
	std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, size_t modified_index, UINT original_offset, DXGI_FORMAT original_format, INT size_delta
)
{
	const UINT inputSlot = elements[modified_index].InputSlot;

	for (size_t i = 0; i < elements.size(); ++i)
	{
		if (i == modified_index)
			continue;

		D3D11_INPUT_ELEMENT_DESC& element = elements[i];

		if (element.InputSlot != inputSlot)
			continue;

		if (element.AlignedByteOffset == D3D11_APPEND_ALIGNED_ELEMENT)
			continue;

		// Elements at or after the modified element's original byte offset shift by the size delta.
		// original_offset is already a byte offset;
		// adding the format enum to it
		// (as this used to do) produced a meaningless boundary that moved unrelated elements.
		if (element.AlignedByteOffset >= original_offset) {
			element.AlignedByteOffset = static_cast<UINT>(static_cast<INT>(element.AlignedByteOffset) + size_delta);
		}
	}
}

static bool MatchesInputLayoutOverride(const D3D11_INPUT_ELEMENT_DESC& element, const InputLayoutElementOverride::Match& match)
{
	if (!match.semantic_name.empty())
	{
		if (!element.SemanticName)
			return false;

		if (strcmp(match.semantic_name.c_str(), element.SemanticName))
			return false;
	}

	if (match.semantic_index != UINT32_MAX && match.semantic_index != element.SemanticIndex)
		return false;

	if (match.input_slot != UINT32_MAX && match.input_slot != element.InputSlot)
		return false;

	if (match.format != DXGI_FORMAT_UNKNOWN && match.format != element.Format)
		return false;

	if (match.format_byte_size != UINT32_MAX && match.format_byte_size != dxgi_format_size(element.Format))
		return false;

	if (match.aligned_byte_offset != UINT32_MAX && match.aligned_byte_offset != element.AlignedByteOffset)
		return false;

	return true;
}

static void ApplyInputLayoutOverride(D3D11_INPUT_ELEMENT_DESC& element, const InputLayoutElementOverride::Replace& replace)
{
	if (!replace.semantic_name.empty())
	{
		element.SemanticName = replace.semantic_name.c_str();
	}

	if (replace.semantic_index != UINT32_MAX)
	{
		element.SemanticIndex = replace.semantic_index;
	}

	if (replace.format != DXGI_FORMAT_UNKNOWN)
	{
		element.Format = replace.format;
	}

	if (replace.aligned_byte_offset != UINT32_MAX)
	{
		element.AlignedByteOffset = replace.aligned_byte_offset;
	}
}

static bool ApplyInputLayoutOverrides(std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, const CommandListState* state)
{
	bool modified = false;

	for (size_t i = 0; i < elements.size(); ++i)
	{
		D3D11_INPUT_ELEMENT_DESC& element = elements[i];

		const DXGI_FORMAT original_format = element.Format;
		const UINT original_offset = element.AlignedByteOffset;

		bool element_modified = false;

		for (const auto& element_override : state->input_layout_overrides)
		{
			if (!MatchesInputLayoutOverride(element, element_override->match))
				continue;

			ApplyInputLayoutOverride(element, element_override->replace);
			element_modified = true;
		}

		if (!element_modified)
			continue;

		if ((element.Format != original_format) && (original_offset != D3D11_APPEND_ALIGNED_ELEMENT))
		{
			const INT size_delta = static_cast<INT>(dxgi_format_size(element.Format)) - static_cast<INT>(dxgi_format_size(original_format));

			if (size_delta != 0)
				RealignInputLayoutOffsets(elements, i, original_offset, original_format, size_delta);
		}

		modified = true;
	}

	return modified;
}

static bool IsFirstWarning(InputLayoutElementOverride& element_override, const xxmi::d3d11::D3D11InputLayout* layout)
{
	const std::lock_guard lock(element_override.warned_mutex);

	return element_override.warned_layouts.insert(layout).second;
}

static void WarnUnmatchedOverrides(const wchar_t* ini_section, const std::vector<D3D11_INPUT_ELEMENT_DESC>& elements,
		const CommandListState* state, const xxmi::d3d11::D3D11InputLayout* layout)
{
	for (InputLayoutElementOverride* element_override : state->input_layout_overrides)
	{
		const InputLayoutElementOverride::Match& match = element_override->match;

		const bool matched = std::any_of(elements.begin(), elements.end(),
			[&match](const D3D11_INPUT_ELEMENT_DESC& element) { return MatchesInputLayoutOverride(element, match); });

		if (matched || !IsFirstWarning(*element_override, layout))
			continue;

		LogOverlayW(LOG_WARNING, L"The input layout has no element %hs%u in vb%u to override\n - [%ls]\n",
			match.semantic_name.c_str(), match.semantic_index, match.input_slot, ini_section);
	}
}

void UpdateInputLayout(const wchar_t* ini_section, CommandListState* state)
{
	xxmi::d3d11::D3D11InputLayout* current_layout = nullptr;

	state->mContext->IAGetInputLayout(reinterpret_cast<ID3D11InputLayout**>(&current_layout));

	if (!current_layout)
		return;

	std::vector<D3D11_INPUT_ELEMENT_DESC> elements(current_layout->GetElements(), current_layout->GetElements() + current_layout->GetElementCount());

	WarnUnmatchedOverrides(ini_section, elements, state, current_layout);

	if (ApplyInputLayoutOverrides(elements, state))
	{
		ID3D11InputLayout* new_layout = nullptr;

		const HRESULT hr = state->mDevice->CreateCustomInputLayout(
			elements.data(), static_cast<UINT>(elements.size()), current_layout->GetShaderSignature(), current_layout->GetShaderSignatureSize(), &new_layout
		);

		if (SUCCEEDED(hr) && new_layout)
		{

			state->mContext->DeferInputLayoutOverride(static_cast<xxmi::d3d11::D3D11InputLayout*>(new_layout));
		}
		else
		{
			LogOverlayW(LOG_WARNING, L"Failed to create modified InputLayout\n - [%ls]\n", ini_section);
		}
	}

	current_layout->Release();

	state->input_layout_overrides.clear();
}


void FlushD3D11ScriptState(CommandListState* state)
{
	D3D11_MAPPED_SUBRESOURCE mappedResource;
	HRESULT hr;

	if (state->update_params && state->mDevice->mIniTexture) {
		hr = state->mOrigContext1->Map(state->mDevice->mIniTexture, 0, D3D11_MAP_WRITE_DISCARD, 0, &mappedResource);
		if (FAILED(hr)) {
			LogInfo("CommandListFlushState: Map failed\n");
			return;
		}
		memcpy(mappedResource.pData, G->config_d3d11.iniParams.data(), sizeof(xxmi::core::Float4) * G->config_d3d11.iniParams.size());
		state->mOrigContext1->Unmap(state->mDevice->mIniTexture, 0);
		state->update_params = false;
		Profiling::iniparams_updates++;
	}
}

// An empty list leaves the context exactly as it found it:
// no state to set up, nothing to resolve, nothing to flush.
// Binds pending on the context are the exception, since a run flushes them on its way out.
static bool RunHasNothingToDo(const xxmi::d3d11::D3D11Context *context, CommandList *command_list)
{
	return command_list->empty() && context->mPendingBinds.Empty();
}

static void RunCommandListComplete(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		ID3D11Resource **resource,
		ID3D11View *view,
		const bool post,
		const xxmi::GraphicsEventType event_type,
		xxmi::PreSkips *pre_skips)
{
	if (RunHasNothingToDo(context, command_list))
		return;

	CommandListState state({xxmi::GraphicsApi::DirectX11, event_type, call_info});
	state.mDevice = device;
	state.mContext = context;
	state.mOrigDevice1 = device->GetPassThroughOrigDevice1();
	state.mOrigContext1 = context->GetPassThroughOrigContext1();

	state.call_info = call_info;
	state.resource = resource;
	state.view = view;
	state.post = post;

	const PendingBindsRun run(context->mPendingBinds);

	// A draw's two lists pair through the draw; every other pair through the ledger its caller owns:
	state.shared_pre_skips = call_info ? &call_info->skipped_pre_gates : pre_skips;

	SetLoadGateDevice(state.mOrigDevice1);

	// Every resource this run reads is resolved once,
	// however many conditions and properties ask for it, until something binds:
	const ResolvedResourceScope resolved(&state);

	// Commit any input-layout overrides the script queued.
	// The check used to run before RunD3D11Script on a fresh state,
	// so input_layout_overrides was always empty and this never fired;
	// queued overrides are applied by DrawCommand::run just before the injected draw instead.
	RunD3D11Script(command_list, &state);

	if (!post && !state.input_layout_overrides.empty())
		UpdateInputLayout(command_list->ini_section.c_str(), &state);

	// An aborted list and the recursion limit leave binds pending as well:
	// nothing outside a run may find one, other than a draw that holds them for its next run.
	if (!context->mPendingBinds.KeptAtRunEnd())
		FlushD3D11ScriptSlots(&state);

	FlushD3D11ScriptState(&state);
}

void RunCommandListInScope(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		bool post)
{
	using xxmi::GraphicsEventType;

	auto event_type = GraphicsEventType::Standalone;
	ID3D11Resource **resource = nullptr;

	if (call_info) {
		resource = reinterpret_cast<ID3D11Resource**>(call_info->indirect_buffer);
		event_type = call_info->type == DrawCall::Dispatch || call_info->type == DrawCall::DispatchIndirect
			? GraphicsEventType::Dispatch : GraphicsEventType::Draw;
	}

	RunCommandListComplete(device, context, command_list,
		call_info, resource, nullptr, post, event_type, nullptr);
}

void RunCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		const bool post, const xxmi::GraphicsEventType event_type,
		xxmi::PreSkips *pre_skips)
{
	if (call_info)
		RunCommandListInScope(device, context, command_list, call_info, post);
	else
		RunCommandListComplete(device, context, command_list, nullptr, nullptr, nullptr, post, event_type, pre_skips);
}

void RunResourceCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		ID3D11Resource **resource,
		bool post)
{
	RunCommandListComplete(device, context, command_list,
			nullptr, resource, nullptr, post, xxmi::GraphicsEventType::Resource, nullptr);
}

void RunViewCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		ID3D11View *view,
		bool post, xxmi::PreSkips &pre_skips)
{
	ID3D11Resource *res = nullptr;

	// Before GetResource(), whose AddRef and Release are the cost being skipped:
	if (RunHasNothingToDo(context, command_list))
		return;

	if (view)
		view->GetResource(&res);

	RunCommandListComplete(device, context, command_list,
			nullptr, &res, view, post, xxmi::GraphicsEventType::ClearView, &pre_skips);

	if (res)
		res->Release();
}

CommandListState::CommandListState(const xxmi::GraphicsEvent event) :
	ExecutionContext(event),
	mDevice(nullptr),
	mContext(nullptr),
	mOrigDevice1(nullptr),
	mOrigContext1(nullptr),
	rt_width(-1),
	rt_height(-1),
	call_info(nullptr),
	scissor_valid(false),
	this_target(nullptr),
	resource(nullptr),
	view(nullptr),
	cursor_mask_tex(nullptr),
	cursor_color_tex(nullptr),
	cursor_mask_view(nullptr),
	cursor_color_view(nullptr),
	resolved_resources(nullptr),
	resolved_count(0),
	resolved_capacity(0)
{
	memset(&cursor_info, 0, sizeof(CURSORINFO));
	memset(&cursor_info_ex, 0, sizeof(ICONINFO));
	memset(&window_rect, 0, sizeof(RECT));
}

CommandListState::~CommandListState()
{
	if (cursor_info_ex.hbmMask)
		DeleteObject(cursor_info_ex.hbmMask);

	if (cursor_info_ex.hbmColor)
		DeleteObject(cursor_info_ex.hbmColor);

	if (cursor_mask_view)
		cursor_mask_view->Release();

	if (cursor_mask_tex)
		cursor_mask_tex->Release();

	if (cursor_color_view)
		cursor_color_view->Release();

	if (cursor_color_tex)
		cursor_color_tex->Release();
}

bool CommandListState::SkipDraw()
{
	if (!call_info)
		return false;

	call_info->skip = true;
	return true;
}

void CommandListState::ScriptLog(const wchar_t *msg)
{
	// Same bytes as COMMAND_LIST_LOG: the caller's line carries its own "\n",
	// so no newline is appended here.
	mContext->FrameAnalysisLog("3DMigoto%*s %S", recursion + extra_indent, "", msg);
}

bool CommandListState::ScriptLogEnabled() const
{
	// FrameAnalysisLog only writes in these two cases, so anything else would be dropped:
	return G->analysis.analyse_frame || gLogVerbosity >= LogVerbosity::DEBUG;
}

CommandListState *EnterD3D11Command(xxmi::ExecutionContext &context, const bool keeps_binds)
{
	CommandListState *state = &as_d3d11_state(context);

	if (!state->mContext->mPendingBinds.Empty() && !keeps_binds)
		FlushD3D11ScriptSlots(state);

	return state;
}
