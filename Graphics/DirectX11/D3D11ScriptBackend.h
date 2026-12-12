#pragma once

#include "D3D11Objects.h"

#include <cassert>
#include <vector>
#include <d3d11_1.h>

#include "../../Core/Runtime/ExecutionContext.h"
#include "../../Core/Runtime/ScriptProgram.h"
#include "../../Core/Runtime/ScriptRuntime.h"
#include "DrawCallInfo.h"

class ResourceCopyTarget;
struct ResolvedResource;

using CommandList = xxmi::ScriptProgram;
using CommandListCommand = xxmi::ScriptCommand;
using CommandListVariable = xxmi::ScriptVariable;
using CommandListVariables = xxmi::ScriptVariables;
using CommandListScope = xxmi::VariableScope;
using xxmi::VariableFlags;
using xxmi::command_list_globals;
using xxmi::find_local_variable;
using xxmi::persistent_variables;
using xxmi::unknown_variables;

struct InputLayoutElementOverride {
	struct Match {
		std::string semantic_name;                // empty = wildcard
		UINT semantic_index = UINT32_MAX;         // UINT32_MAX = wildcard
		UINT input_slot = UINT32_MAX;             // UINT32_MAX = wildcard
		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; // UNKNOWN = wildcard
		UINT format_byte_size = UINT32_MAX;       // UINT32_MAX = wildcard
		UINT aligned_byte_offset = UINT32_MAX;    // UINT32_MAX = wildcard
	} match;
	struct Replace {
		std::string semantic_name;                // empty = don't change
		UINT semantic_index = UINT32_MAX;         // UINT32_MAX = don't change
		DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN; // DXGI_FORMAT_UNKNOWN = don't change
		UINT aligned_byte_offset = UINT32_MAX;   // UINT32_MAX = don't change
	} replace;
};

class CommandListState : public xxmi::ExecutionContext {
public:
	xxmi::d3d11::D3D11Device *mDevice;
	xxmi::d3d11::D3D11Context *mContext;
	ID3D11Device1 *mOrigDevice1;
	ID3D11DeviceContext1 *mOrigContext1;

	// Used to avoid querying the render target dimensions twice in the
	// common case we are going to store both width & height in separate
	// ini params:
	float rt_width, rt_height;
	DrawCallInfo *call_info;

	bool scissor_valid;
	D3D11_RECT scissor_rects[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];

	// If set this resource is in some way related to the command list
	// invocation - a constant buffer we are analysing, a render target
	// being cleared, etc.
	ResourceCopyTarget *this_target;
	ID3D11Resource **resource;
	ID3D11View *view;
	std::vector<InputLayoutElementOverride*> input_layout_overrides;

	// TODO: Cursor info and resources would be better off being cached
	// somewhere that is updated at most once per frame rather than once
	// per command list execution, and we would ideally skip the resource
	// creation if the cursor is unchanged.
	CURSORINFO cursor_info;
	POINT cursor_window_coords;
	ICONINFO cursor_info_ex;
	ID3D11Texture2D *cursor_mask_tex;
	ID3D11Texture2D *cursor_color_tex;
	ID3D11ShaderResourceView *cursor_mask_view;
	ID3D11ShaderResourceView *cursor_color_view;
	RECT window_rect;

	// Resources resolved by a property read or a filter index comparison during a run,
	// in storage ResolvedResourceScope owns for the length of that run.
	// Emptied by anything that binds, which is what stops a resolve outliving what it read.
	ResolvedResource *resolved_resources;
	unsigned resolved_count;
	unsigned resolved_capacity;

	std::int64_t profiling_time_recursive = 0;

	// Anything that needs to be updated at the end of the command list:
	bool update_params;

	explicit CommandListState(xxmi::GraphicsEvent event);
	~CommandListState() override;
	bool SkipDraw() override;
	void ScriptLog(const wchar_t *msg) override;
	bool ScriptLogEnabled() const override;
};

// The DX11 backend creates every context its commands and expressions run on,
// so the downcast is only checked in debug builds, off the per-command path:
inline CommandListState &as_d3d11_state(xxmi::ExecutionContext &context)
{
	assert(dynamic_cast<CommandListState *>(&context));
	return static_cast<CommandListState &>(context);
}

class D3D11ScriptCommand : public CommandListCommand {
public:
	// Builds anything derived from the parsed fields once, after the parser set ini_line,
	// so run() never has to touch shared state:
	virtual void finalise() {}
	virtual bool optimise(xxmi::d3d11::D3D11Device *device) { return false; }
	virtual bool noop(bool post, bool ignore_cto_pre, bool ignore_cto_post) { return false; }
	// Only true for a command that neither depends on nor changes the real bindings,
	// except through the points that flush for themselves,
	// such as ResourceCopyTarget::GetResource() and SetResource().
	// Anything else has them flushed before it runs:
	bool keeps_pending_binds() const { return keeps_binds; }

protected:
	// Set by the constructor, or by finalise() when it depends on the parsed fields:
	bool keeps_binds = false;
};

void RunD3D11Script(CommandList *command_list, CommandListState *state, bool recursive = true);
// For a command that runs nested lists itself and still has them profiled:
xxmi::ScriptRunObserver &D3D11Observer();
// Flushes for a run, and drops the resolves the bind order would make stale:
void FlushD3D11ScriptSlots(CommandListState *state);
void FlushD3D11ScriptState(CommandListState *state);
// Defined in D3D11Context.h, which this header cannot include:
inline bool HasPendingBinds(const CommandListState *state);

// The entry point of every D3D11 command: one virtual call, then a direct call to Derived::Run().
// A Core command cannot touch D3D11, so it runs without this and needs no flush.
template <class Derived, class Base = D3D11ScriptCommand>
class D3D11Command : public Base {
public:
	void run(xxmi::ExecutionContext &context) final
	{
		CommandListState *state = &as_d3d11_state(context);

		if (HasPendingBinds(state) && !this->keeps_pending_binds())
			FlushD3D11ScriptSlots(state);

		static_cast<Derived *>(this)->Run(state);
	}
};
void UpdateInputLayout(const wchar_t *ini_section, CommandListState *state);

// Makes the binds that command list runs left pending instead of flushing them at their end:
void FlushPendingBinds(xxmi::d3d11::D3D11Context *context);

// Keeps the binds of the top level runs made while it lives pending, and makes them on the way out.
class PendingBindsHold {
public:
	explicit PendingBindsHold(xxmi::d3d11::D3D11Context *context);
	~PendingBindsHold();
	PendingBindsHold(const PendingBindsHold &) = delete;
	PendingBindsHold &operator=(const PendingBindsHold &) = delete;

private:
	xxmi::d3d11::D3D11Context *context;
};

void RunCommandListInScope(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list, DrawCallInfo *call_info,
		bool post);
void RunCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list, DrawCallInfo *call_info,
		bool post, xxmi::GraphicsEventType event_type = xxmi::GraphicsEventType::Standalone);
void RunResourceCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list, ID3D11Resource **resource,
		bool post);
void RunViewCommandList(xxmi::d3d11::D3D11Device *device,
		xxmi::d3d11::D3D11Context *context,
		CommandList *command_list, ID3D11View *view,
		bool post);
