#include "../../Platform/Windows/lock.h"

#include "D3D11ScriptBackend.h"
#include "Commands/CommandList.h"
#include "Commands/CommandListLog.h"
#include "D3D11Context.h"
#include "D3D11Device.h"
#include "Diagnostics/profiling.h"
#include "../../Script/Runtime/ScriptRuntime.h"
#include "../Common/GraphicsBackend.h"

// Command lists and commands register themselves in the profiling sets the
// first time they run in a collection window. The generation counter lets
// them notice a new window from a cheap compare instead of a set insert on
// every execution, which at thousands of executions per frame was a
// measurable chunk of the "Command lists total" it reports:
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

void D3D11ScriptCommand::run(xxmi::ExecutionContext &context)
{
	run(&dynamic_cast<CommandListState&>(context));
}

void RunD3D11Script(CommandList *command_list, CommandListState *state, bool recursive)
{
	static D3D11ScriptObserver observer;
	xxmi::RunScriptProgram(*command_list, *state, recursive, &observer);
}

#pragma region InputLayoutOverride

static void RealignInputLayoutOffsets(
	std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, size_t modified_index, UINT original_offset, DXGI_FORMAT original_format, INT size_delta
)
{
	const UINT inputSlot = elements[modified_index].InputSlot;

	//LogInfo("RealignInputLayoutOffsets: index=%zu slot=%u originalOffset=%u sizeDelta=%d\n", modifiedIndex, inputSlot, originalOffset, sizeDelta);

	for (size_t i = 0; i < elements.size(); ++i)
	{
		if (i == modified_index)
			continue;

		D3D11_INPUT_ELEMENT_DESC& element = elements[i];

		if (element.InputSlot != inputSlot)
			continue;

		if (element.AlignedByteOffset == D3D11_APPEND_ALIGNED_ELEMENT)
			continue;

		UINT boundary = original_format + dxgi_format_size(original_format);

		if (element.AlignedByteOffset >= boundary) {
			//LogInfo("  Element %zu offset %u -> %u\n", i, element.AlignedByteOffset, static_cast<UINT>(static_cast<INT>(element.AlignedByteOffset) + sizeDelta));
			element.AlignedByteOffset = static_cast<UINT>(static_cast<INT>(element.AlignedByteOffset) + size_delta);
		}
	}
}

static bool MatchesInputLayoutOverride(const D3D11_INPUT_ELEMENT_DESC& element, const InputLayoutElementOverride::Match& match)
{
	//LogInfo("Matching override: semantic=%s index=%u slot=%u format=%s offset=%u | "
	//	"match: semantic=%s index=%u slot=%u format=%s offset=%u\n",
	//	element.SemanticName ? element.SemanticName : "<null>",
	//	element.SemanticIndex,
	//	element.InputSlot,
	//	TexFormatStr(element.Format),
	//	element.AlignedByteOffset,
	//	match.semantic_name.empty() ? "<any>" : match.semantic_name.c_str(),
	//	match.semantic_index,
	//	match.input_slot,
	//	TexFormatStr(match.format),
	//	match.aligned_byte_offset);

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
	//LogInfo("Applying override to %s\n", element.SemanticName ? element.SemanticName : "<null>");

	if (!replace.semantic_name.empty())
	{
		//LogInfo("  SemanticName: %s -> %s\n", element.SemanticName ? element.SemanticName : "<null>", replace.semantic_name.c_str());
		element.SemanticName = replace.semantic_name.c_str();
	}

	if (replace.semantic_index != UINT32_MAX)
	{
		//LogInfo("  SemanticIndex: %u -> %u\n", element.SemanticIndex, replace.semantic_index);
		element.SemanticIndex = replace.semantic_index;
	}

	if (replace.format != DXGI_FORMAT_UNKNOWN)
	{
		//LogInfo("  Format: %s -> %s\n", TexFormatStr(element.Format), TexFormatStr(replace.format));
		element.Format = replace.format;
	}

	if (replace.aligned_byte_offset != UINT32_MAX)
	{
		//LogInfo("  Offset: %u -> %u\n", element.AlignedByteOffset, replace.aligned_byte_offset);
		element.AlignedByteOffset = replace.aligned_byte_offset;
	}
}

static bool ApplyInputLayoutOverrides(std::vector<D3D11_INPUT_ELEMENT_DESC>& elements, CommandListState* state)
{
	bool modified = false;

	//LogInfo("ApplyInputLayoutOverrides: element count=%zu\n", elements.size());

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

		//LogInfo("Element %zu modified\n", i);

		if ((element.Format != original_format) && (original_offset != D3D11_APPEND_ALIGNED_ELEMENT))
		{
			INT size_delta = static_cast<INT>(dxgi_format_size(element.Format)) - static_cast<INT>(dxgi_format_size(original_format));

			//LogInfo("Format changed: old=%s new=%s sizeDelta=%d\n",
			//	TexFormatStr(original_format), TexFormatStr(element.Format), size_delta);

			if (size_delta != 0)
				RealignInputLayoutOffsets(elements, i, original_offset, original_format, size_delta);
		}

		modified = true;
	}

	return modified;
}

void UpdateInputLayout(const wchar_t* ini_section, CommandListState* state)
{
	//LogInfo("UpdateInputLayout called\n");

	xxmi::d3d11::D3D11InputLayout* current_layout = nullptr;

	state->mContext->IAGetInputLayout(reinterpret_cast<ID3D11InputLayout**>(&current_layout));

	if (!current_layout)
		return;

	//LogInfo("Original InputLayout elements: %u\n", current_layout->GetElementCount());
	//for (UINT i = 0; i < current_layout->GetElementCount(); i++)
	//{
	//	const auto& e = current_layout->GetElements()[i];

	//	LogInfo("[%u] %s index=%u slot=%u format=%s offset=%u\n",
	//		i,
	//		e.SemanticName ? e.SemanticName : "<null>",
	//		e.SemanticIndex,
	//		e.InputSlot,
	//		TexFormatStr(e.Format),
	//		e.AlignedByteOffset);
	//}

	std::vector<D3D11_INPUT_ELEMENT_DESC> elements(current_layout->GetElements(), current_layout->GetElements() + current_layout->GetElementCount());

	//LogInfo("ApplyInputLayoutOverrides: override count=%zu\n", state->input_layout_overrides.size());

	//for (size_t i = 0; i < state->input_layout_overrides.size(); i++)
	//{
	//	const auto& o = state->input_layout_overrides[i];

	//	LogInfo("Override[%zu]: semantic='%s' index=%u slot=%u format=%s\n",
	//		i,
	//		o->match.semantic_name.empty() ? "<empty>" : o->match.semantic_name.c_str(),
	//		o->match.semantic_index,
	//		o->match.input_slot,
	//		TexFormatStr(o->replace.format));
	//}

	if (ApplyInputLayoutOverrides(elements, state))
	{
		ID3D11InputLayout* new_layout = nullptr;

		HRESULT hr = state->mDevice->CreateCustomInputLayout(
			elements.data(), static_cast<UINT>(elements.size()), current_layout->GetShaderSignature(), current_layout->GetShaderSignatureSize(), &new_layout
		);

		if (SUCCEEDED(hr) && new_layout)
		{

			//xxmi::d3d11::D3D11InputLayout* new_lay = static_cast<xxmi::d3d11::D3D11InputLayout*>(new_layout);

			//LogInfo("NEW InputLayout elements: %u\n", new_lay->GetElementCount());
			//for (UINT i = 0; i < new_lay->GetElementCount(); i++)
			//{
			//	const auto& e = new_lay->GetElements()[i];

			//	LogInfo("[%u] %s index=%u slot=%u format=%s offset=%u\n",
			//		i,
			//		e.SemanticName ? e.SemanticName : "<null>",
			//		e.SemanticIndex,
			//		e.InputSlot,
			//		TexFormatStr(e.Format),
			//		e.AlignedByteOffset);
			//}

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

#pragma endregion InputLayoutOverride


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
		memcpy(mappedResource.pData, G->config.iniParams.data(), sizeof(DirectX::XMFLOAT4) * G->config.iniParams.size());
		state->mOrigContext1->Unmap(state->mDevice->mIniTexture, 0);
		state->update_params = false;
		Profiling::iniparams_updates++;
	}
}

static void RunCommandListComplete(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		ID3D11Resource **resource,
		ID3D11View *view,
		bool post,
		xxmi::GraphicsEventType event_type)
{
	CommandListState state({xxmi::GraphicsApi::DirectX11, event_type, call_info});
	state.mDevice = device;
	state.mContext = context;
	state.mOrigDevice1 = device->GetPassThroughOrigDevice1();
	state.mOrigContext1 = context->GetPassThroughOrigContext1();
	state.slot_cache = &context->mSlotCache;

	state.call_info = call_info;
	state.resource = resource;
	state.view = view;
	state.post = post;

	// Every resource this run reads is resolved once,
	// however many conditions and properties ask for it, until something binds:
	ResolvedResourceScope resolved(&state);

	if (!post && !state.input_layout_overrides.empty())
		UpdateInputLayout(command_list->ini_section.c_str(), &state);

	RunD3D11Script(command_list, &state);
	FlushD3D11ScriptState(&state);
}

// No run is live at a scope boundary, so there are no resolves to invalidate.
struct NoopDropListener : SlotCache::DropListener {
	void OnSlotDropped(wchar_t shader_type, unsigned slot) override {}
};
static NoopDropListener scope_drop_listener;

void FlushSlotCache(xxmi::d3d11::D3D11Context *context)
{
	context->mSlotCache.Flush(context->GetPassThroughOrigContext1(), scope_drop_listener);
}

void EndSlotCacheScope(xxmi::d3d11::D3D11Context *context)
{
	FlushSlotCache(context);
	context->mSlotCache.Reset();
}

void RunCommandListInScope(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		bool post)
{
	using xxmi::GraphicsEventType;

	auto event_type = GraphicsEventType::Standalone;
	ID3D11Resource **resource = NULL;

	if (call_info) {
		resource = (ID3D11Resource**)call_info->indirect_buffer;
		event_type = call_info->type == DrawCall::Dispatch || call_info->type == DrawCall::DispatchIndirect
			? GraphicsEventType::Dispatch : GraphicsEventType::Draw;
	}

	RunCommandListComplete(device, context, command_list,
		call_info, resource, NULL, post, event_type);
}

void RunCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		DrawCallInfo *call_info,
		bool post, xxmi::GraphicsEventType event_type)
{
	if (call_info)
		RunCommandListInScope(device, context, command_list, call_info, post);
	else
		RunCommandListComplete(device, context, command_list, NULL, NULL, NULL, post, event_type);

	EndSlotCacheScope(context);
}

void RunResourceCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		ID3D11Resource **resource,
		bool post)
{
	RunCommandListComplete(device, context, command_list,
			NULL, resource, NULL, post, xxmi::GraphicsEventType::Resource);
	EndSlotCacheScope(context);
}

void RunViewCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list,
		ID3D11View *view,
		bool post)
{
	ID3D11Resource *res = NULL;

	if (view)
		view->GetResource(&res);

	RunCommandListComplete(device, context, command_list,
			NULL, &res, view, post, xxmi::GraphicsEventType::ClearView);
	EndSlotCacheScope(context);

	if (res)
		res->Release();
}

CommandListState::CommandListState(xxmi::GraphicsEvent event) :
	ExecutionContext(event),
	mDevice(NULL),
	mContext(NULL),
	mOrigDevice1(NULL),
	mOrigContext1(NULL),
	slot_cache(nullptr),
	rt_width(-1),
	rt_height(-1),
	call_info(NULL),
	scissor_valid(false),
	this_target(NULL),
	resource(NULL),
	view(NULL),
	cursor_mask_tex(NULL),
	cursor_color_tex(NULL),
	cursor_mask_view(NULL),
	cursor_color_view(NULL),
	resolved_resources(NULL),
	resolved_count(0),
	resolved_capacity(0),
	update_params(false)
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

namespace {

class D3D11Backend final : public xxmi::GraphicsBackend {
public:
	xxmi::GraphicsApi api() const override { return xxmi::GraphicsApi::DirectX11; }
	const wchar_t *name() const override { return L"D3D11"; }
	void run_script(void *program, void *context) override
	{
		// Backend-private downcast: DX11 commands already expect
		// CommandListState, which is this backend's ExecutionContext.
		RunD3D11Script(static_cast<xxmi::ScriptProgram *>(program),
				static_cast<CommandListState *>(context));
	}
};

const D3D11Backend d3d11_backend;

const bool d3d11_registered = [] {
	xxmi::BackendRegistry::register_backend(&d3d11_backend);
	return true;
}();

}
