// Include before util.h (or any header that includes util.h),
// to get pretty version of LockResourceCreationMode:
#include "Platform/Windows/Os/lock.h"
#include "Graphics/DirectX11/Commands/CommandList.h"
#include "Core/Values.h"
#include "Core/Expressions/Expressions.h"
#include "Graphics/DirectX11/Commands/D3D11Operands.h"
#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "Graphics/DirectX11/D3D11Device.h"
#include "Graphics/DirectX11/D3D11Context.h"
#include "Graphics/DirectX11/Commands/Override.h"
#include "Graphics/DirectX11/Diagnostics/profiling.h"
#include "Graphics/DirectX11/Diagnostics/Hunting.h"
#include "Platform/Windows/Os/cursor.h"
#include <D3DCompiler.h>
#include "Graphics/DirectX11/Commands/CommandListInternal.h"

void PresetCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = &dynamic_cast<CommandListState &>(context);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (exclude)
		preset->Exclude();
	else
		preset->Trigger(this);
}

static UINT get_vertex_count_from_current_vb(ID3D11DeviceContext* mOrigContext1)
{
	ID3D11Buffer* vb;
	D3D11_BUFFER_DESC desc;
	UINT stride;
	UINT offset;

	// Using vb slot 0. This is kind of making an assumption that vb0 is assigned and has per-vertex
	// (not per-instance) data, but that's probably going to be a fairly safe bet in almost every game.
	// We could go to more heorics to check other vertex buffers if slot 0 isn't assigned,
	// and to check the input layout to make sure it holds per-vertex data,
	// but it's probably not worth it, especially as there's no API to get the input layout description,
	// and while we have stored it in private data for frame analysis purposes,
	// querying private data is a slow and not something we want to do in the hot path of the render pipeline.
	//
	// Let's just keep this simple and fast,
	// and if a game comes along that doesn't work with this the modder can always specify the vertex count manually.
	mOrigContext1->IAGetVertexBuffers(0, 1, &vb, &stride, &offset);
	if (!vb)
		return 0;

	vb->GetDesc(&desc);
	vb->Release();

	return (desc.ByteWidth - offset) / stride;
}

static UINT get_index_count_from_current_ib(ID3D11DeviceContext *mOrigContext1)
{
	ID3D11Buffer *ib;
	D3D11_BUFFER_DESC desc;
	DXGI_FORMAT format;
	UINT offset;

	mOrigContext1->IAGetIndexBuffer(&ib, &format, &offset);
	if (!ib)
		return 0;

	ib->GetDesc(&desc);
	ib->Release();

	switch(format) {
		case DXGI_FORMAT_R16_UINT:
			return (desc.ByteWidth - offset) / 2;
		case DXGI_FORMAT_R32_UINT:
			return (desc.ByteWidth - offset) / 4;
	}

	return 0;
}

void DrawCommand::do_indirect_draw_call(CommandListState *state, const char *name,
		void (__stdcall ID3D11DeviceContext::*IndirectDrawCall)(THIS_
		ID3D11Buffer *pBufferForArgs,
		UINT AlignedByteOffsetForArgs))
{
	ResourceCopyInfo info;
	UINT arg = xxmi::uint_from_float(args[0].evaluate(state));

	ID3D11Resource *resource = indirect_buffer.GetResource(state, &info);
	if (info.view)
		info.view->Release();

	if (!resource) {
		COMMAND_LIST_LOG(state, "[%S] %s(%p, %u) -> INDIRECT BUFFER IS NULL\n",
				ini_section.c_str(), name, resource, arg);
		return;
	}

	COMMAND_LIST_LOG(state, "[%S] %s(%p, %u)\n", ini_section.c_str(), name, resource, arg);

	(state->mOrigContext1->*IndirectDrawCall)(static_cast<ID3D11Buffer*>(resource), arg);

	resource->Release();
}

void DrawCommand::eval_args(int nargs, INT result[5], CommandListState *state)
{
	for (int i = 0; i < nargs; i++)
		result[i] = xxmi::int_from_float(args[i].evaluate(state));
}

void DrawCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = &dynamic_cast<CommandListState &>(context);

	xxmi::d3d11::D3D11Context *mContext = state->mContext;
	ID3D11DeviceContext *mOrigContext1 = state->mOrigContext1;
	const DrawCallInfo *info = state->call_info;
	UINT auto_count = 0;
	INT eargs[5];

	// If this command list was triggered from something currently skipped due to hunting,
	// we also skip any custom draw calls,
	// so that if we are replacing the original draw call we will still be able to see the object being hunted.
	if (info && info->hunting_skip) {
		COMMAND_LIST_LOG(state, "[%S] Draw -> SKIPPED DUE TO HUNTING\n", ini_section.c_str());
		return;
	}

	// Plug input layout override right before a custom draw call.
	if (!state->input_layout_overrides.empty()) {
		UpdateInputLayout(ini_section.c_str(), state);
		state->mContext->OverrideInputLayout();
	}

	// Ensure IniParams are visible:
	FlushD3D11ScriptState(state);

	FlushD3D11ScriptSlots(state);

	Profiling::injected_draw_calls++;

	switch (type) {
		case DrawCommandType::DRAW:
			eval_args(2, eargs, state);
			COMMAND_LIST_LOG(state, "[%S] Draw(%u, %u)\n", ini_section.c_str(), eargs[0], eargs[1]);
			mOrigContext1->Draw(eargs[0], eargs[1]);
			break;
		case DrawCommandType::DRAW_AUTO:
			COMMAND_LIST_LOG(state, "[%S] DrawAuto()\n", ini_section.c_str());
			mOrigContext1->DrawAuto();
			break;
		case DrawCommandType::DRAW_INDEXED:
			eval_args(3, eargs, state);
			COMMAND_LIST_LOG(state, "[%S] DrawIndexed(%u, %u, %i)\n", ini_section.c_str(), eargs[0], eargs[1], static_cast<INT>(eargs[2]));
			mOrigContext1->DrawIndexed(eargs[0], eargs[1], eargs[2]);
			break;
		case DrawCommandType::DRAW_INDEXED_INSTANCED:
			eval_args(5, eargs, state);
			COMMAND_LIST_LOG(state, "[%S] DrawIndexedInstanced(%u, %u, %u, %i, %u)\n", ini_section.c_str(), eargs[0], eargs[1], eargs[2], static_cast<INT>(eargs[3]), eargs[4]);
			mOrigContext1->DrawIndexedInstanced(eargs[0], eargs[1], eargs[2], eargs[3], eargs[4]);
			break;
		case DrawCommandType::DRAW_INSTANCED:
			eval_args(4, eargs, state);
			COMMAND_LIST_LOG(state, "[%S] DrawInstanced(%u, %u, %u, %u)\n", ini_section.c_str(), eargs[0], eargs[1], eargs[2], eargs[3]);
			mOrigContext1->DrawInstanced(eargs[0], eargs[1], eargs[2], eargs[3]);
			break;
		case DrawCommandType::DISPATCH:
			eval_args(3, eargs, state);
			COMMAND_LIST_LOG(state, "[%S] Dispatch(%u, %u, %u)\n", ini_section.c_str(), eargs[0], eargs[1], eargs[2]);
			mOrigContext1->Dispatch(eargs[0], eargs[1], eargs[2]);
			break;
		case DrawCommandType::DRAW_INDEXED_INSTANCED_INDIRECT:
			do_indirect_draw_call(state, "DrawIndexedInstancedIndirect", &ID3D11DeviceContext::DrawIndexedInstancedIndirect);
			break;
		case DrawCommandType::DRAW_INSTANCED_INDIRECT:
			do_indirect_draw_call(state, "DrawInstancedIndirect", &ID3D11DeviceContext::DrawInstancedIndirect);
			break;
		case DrawCommandType::DISPATCH_INDIRECT:
			do_indirect_draw_call(state, "DispatchIndirect", &ID3D11DeviceContext::DispatchIndirect);
			break;
		case DrawCommandType::FROM_CALLER:
			if (!info) {
				COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> NO ACTIVE DRAW CALL\n", ini_section.c_str());
				break;
			}
			switch (info->type) {
				case DrawCall::DrawIndexedInstanced:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawIndexedInstanced(%u, %u, %u, %i, %u)\n", ini_section.c_str(), info->IndexCount, info->InstanceCount, info->FirstIndex, info->FirstVertex, info->FirstInstance);
					mOrigContext1->DrawIndexedInstanced(info->IndexCount, info->InstanceCount, info->FirstIndex, info->FirstVertex, info->FirstInstance);
					break;
				case DrawCall::DrawInstanced:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawInstanced(%u, %u, %u, %u)\n", ini_section.c_str(), info->VertexCount, info->InstanceCount, info->FirstVertex, info->FirstInstance);
					mOrigContext1->DrawInstanced(info->VertexCount, info->InstanceCount, info->FirstVertex, info->FirstInstance);
					break;
				case DrawCall::DrawIndexed:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawIndexed(%u, %u, %i)\n", ini_section.c_str(), info->IndexCount, info->FirstIndex, info->FirstVertex);
					mOrigContext1->DrawIndexed(info->IndexCount, info->FirstIndex, info->FirstVertex);
					break;
				case DrawCall::Draw:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> Draw(%u, %u)\n", ini_section.c_str(), info->VertexCount, info->FirstVertex);
					mOrigContext1->Draw(info->VertexCount, info->FirstVertex);
					break;
				case DrawCall::DrawInstancedIndirect:
					if (!info->indirect_buffer) {
						LogOverlay(LOG_DIRE, "BUG: draw = from_caller -> DrawInstancedIndirect missing args\n");
						break;
					}
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawInstancedIndirect(0x%p, %u)\n", ini_section.c_str(), *info->indirect_buffer, info->args_offset);
					mOrigContext1->DrawInstancedIndirect(*info->indirect_buffer, info->args_offset);
					break;
				case DrawCall::DrawIndexedInstancedIndirect:
					if (!info->indirect_buffer) {
						LogOverlay(LOG_DIRE, "BUG: draw = from_caller -> DrawIndexedInstancedIndirect missing args\n");
						break;
					}
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawIndexedInstancedIndirect(0x%p, %u)\n", ini_section.c_str(), *info->indirect_buffer, info->args_offset);
					mOrigContext1->DrawIndexedInstancedIndirect(*info->indirect_buffer, info->args_offset);
					break;
				case DrawCall::DispatchIndirect:
					if (!info->indirect_buffer) {
						LogOverlay(LOG_DIRE, "BUG: draw = from_caller -> DispatchIndirect missing args\n");
						break;
					}
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DispatchIndirect(0x%p, %u)\n", ini_section.c_str(), *info->indirect_buffer, info->args_offset);
					mOrigContext1->DispatchIndirect(*info->indirect_buffer, info->args_offset);
					break;
				case DrawCall::Dispatch:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> Dispatch(%u, %u, %u)\n", ini_section.c_str(), info->ThreadGroupCountX, info->ThreadGroupCountY, info->ThreadGroupCountZ);
					mOrigContext1->Dispatch(info->ThreadGroupCountX, info->ThreadGroupCountY, info->ThreadGroupCountZ);
					break;
				case DrawCall::DrawAuto:
					COMMAND_LIST_LOG(state, "[%S] Draw = from_caller -> DrawAuto()\n", ini_section.c_str());
					mOrigContext1->DrawAuto();
					break;
				default:
					LogOverlay(LOG_DIRE, "BUG: draw = from_caller -> unknown draw call type\n");
					break;
			}
			break;
		case DrawCommandType::AUTO_VERTEX_COUNT:
			auto_count = get_vertex_count_from_current_vb(mOrigContext1);
			COMMAND_LIST_LOG(state, "[%S] draw = auto -> Draw(%u, 0)\n", ini_section.c_str(), auto_count);
			if (auto_count)
				mOrigContext1->Draw(auto_count, 0);
			else
				COMMAND_LIST_LOG(state, "  Unable to determine vertex count\n");
			break;
		case DrawCommandType::AUTO_INDEX_COUNT:
			auto_count = get_index_count_from_current_ib(mOrigContext1);
			COMMAND_LIST_LOG(state, "[%S] drawindexed = auto -> DrawIndexed(%u, 0, 0)\n", ini_section.c_str(), auto_count);
			if (auto_count)
				mOrigContext1->DrawIndexed(auto_count, 0, 0);
			else
				COMMAND_LIST_LOG(state, "  Unable to determine index count\n");
			break;
		case DrawCommandType::AUTO_INDEX_INSTANCE_COUNT:
			if (!info) {
				COMMAND_LIST_LOG(state, "[%S] drawindexedinstanced = auto -> NO ACTIVE DRAW CALL\n", ini_section.c_str());
				break;
			}
			auto_count = get_index_count_from_current_ib(mOrigContext1);
			COMMAND_LIST_LOG(state, "[%S] drawindexedinstanced = auto -> DrawIndexedInstanced(%u, %u, 0, 0, %u)\n", ini_section.c_str(), auto_count, info->InstanceCount, info->FirstInstance);
			if (auto_count)
				mOrigContext1->DrawIndexedInstanced(auto_count, info->InstanceCount, 0, 0, info->FirstInstance);
			else
				COMMAND_LIST_LOG(state, "  Unable to determine index count\n");
			break;
	}
}

struct saved_shader_inst
{
	ID3D11ClassInstance *instances[256];
	UINT num_instances;

	saved_shader_inst() :
		num_instances(0)
	{}

	~saved_shader_inst()
	{
		UINT i;

		for (i = 0; i < num_instances; i++) {
			if (instances[i])
				instances[i]->Release();
		}
	}
};

static constexpr UINT num_sampler = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;

// What a custom shader run replaces, kept so that it can be put back afterwards.
struct SavedCustomShaderState
{
	ID3D11VertexShader *vs = nullptr;
	ID3D11HullShader *hs = nullptr;
	ID3D11DomainShader *ds = nullptr;
	ID3D11GeometryShader *gs = nullptr;
	ID3D11PixelShader *ps = nullptr;
	ID3D11ComputeShader *cs = nullptr;
	saved_shader_inst vs_inst, hs_inst, ds_inst, gs_inst, ps_inst, cs_inst;
	ID3D11BlendState *blend = nullptr;
	ID3D11DepthStencilState *depth_stencil = nullptr;
	ID3D11RasterizerState *rs = nullptr;
	UINT num_viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	D3D11_VIEWPORT viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	FLOAT blend_factor[4];
	UINT sample_mask;
	UINT stencil_ref;
	struct OMState om_state;
	D3D11_PRIMITIVE_TOPOLOGY topology;
	ID3D11SamplerState *sampler_states[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT] = {};
};

static void bind_custom_shaders(CustomShader &shader, ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	if (shader.vs_override) {
		context->VSGetShader(&saved.vs, saved.vs_inst.instances, &saved.vs_inst.num_instances);
		context->VSSetShader(shader.vs, nullptr, 0);
	}

	if (shader.hs_override) {
		context->HSGetShader(&saved.hs, saved.hs_inst.instances, &saved.hs_inst.num_instances);
		context->HSSetShader(shader.hs, nullptr, 0);
	}

	if (shader.ds_override) {
		context->DSGetShader(&saved.ds, saved.ds_inst.instances, &saved.ds_inst.num_instances);
		context->DSSetShader(shader.ds, nullptr, 0);
	}

	if (shader.gs_override) {
		context->GSGetShader(&saved.gs, saved.gs_inst.instances, &saved.gs_inst.num_instances);
		context->GSSetShader(shader.gs, nullptr, 0);
	}

	if (shader.ps_override) {
		context->PSGetShader(&saved.ps, saved.ps_inst.instances, &saved.ps_inst.num_instances);
		context->PSSetShader(shader.ps, nullptr, 0);
	}

	if (shader.cs_override) {
		context->CSGetShader(&saved.cs, saved.cs_inst.instances, &saved.cs_inst.num_instances);
		context->CSSetShader(shader.cs, nullptr, 0);
	}
}

static void bind_custom_states(CustomShader &shader, ID3D11Device *device,
		ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	if (shader.blend_override) {
		context->OMGetBlendState(&saved.blend, saved.blend_factor, &saved.sample_mask);
		shader.merge_blend_states(saved.blend, saved.blend_factor, saved.sample_mask, device);
		context->OMSetBlendState(shader.blend_state, shader.blend_factor, shader.blend_sample_mask);
	}

	if (shader.depth_stencil_override) {
		context->OMGetDepthStencilState(&saved.depth_stencil, &saved.stencil_ref);
		shader.merge_depth_stencil_states(saved.depth_stencil, saved.stencil_ref, device);
		context->OMSetDepthStencilState(shader.depth_stencil_state, shader.stencil_ref);
	}

	if (shader.rs_override) {
		context->RSGetState(&saved.rs);
		shader.merge_rasterizer_states(saved.rs, device);
		context->RSSetState(shader.rs_state);
	}

	if (shader.topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) {
		context->IAGetPrimitiveTopology(&saved.topology);
		context->IASetPrimitiveTopology(shader.topology);
	}

	if (shader.sampler_override) {
		context->PSGetSamplers(0, num_sampler, saved.sampler_states);
		context->PSSetSamplers(0, 1, &shader.sampler_state); //just one slot for the moment TODO: allow more via *.ini file
	}
}

static void restore_shaders(CustomShader &shader, ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	if (shader.vs_override)
		context->VSSetShader(saved.vs, saved.vs_inst.instances, saved.vs_inst.num_instances);

	if (shader.hs_override)
		context->HSSetShader(saved.hs, saved.hs_inst.instances, saved.hs_inst.num_instances);

	if (shader.ds_override)
		context->DSSetShader(saved.ds, saved.ds_inst.instances, saved.ds_inst.num_instances);

	if (shader.gs_override)
		context->GSSetShader(saved.gs, saved.gs_inst.instances, saved.gs_inst.num_instances);

	if (shader.ps_override)
		context->PSSetShader(saved.ps, saved.ps_inst.instances, saved.ps_inst.num_instances);

	if (shader.cs_override)
		context->CSSetShader(saved.cs, saved.cs_inst.instances, saved.cs_inst.num_instances);
}

static void restore_states(CustomShader &shader, ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	if (shader.blend_override)
		context->OMSetBlendState(saved.blend, saved.blend_factor, saved.sample_mask);

	if (shader.depth_stencil_override)
		context->OMSetDepthStencilState(saved.depth_stencil, saved.stencil_ref);

	if (shader.rs_override)
		context->RSSetState(saved.rs);

	if (shader.topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED)
		context->IASetPrimitiveTopology(saved.topology);

	if (shader.sampler_override)
		context->PSSetSamplers(0, num_sampler, saved.sampler_states);
}

static void release_saved_state(SavedCustomShaderState &saved)
{
	if (saved.vs)
		saved.vs->Release();

	if (saved.hs)
		saved.hs->Release();

	if (saved.ds)
		saved.ds->Release();

	if (saved.gs)
		saved.gs->Release();

	if (saved.ps)
		saved.ps->Release();

	if (saved.cs)
		saved.cs->Release();

	if (saved.blend)
		saved.blend->Release();

	if (saved.depth_stencil)
		saved.depth_stencil->Release();

	if (saved.rs)
		saved.rs->Release();

	for (UINT i = 0; i < num_sampler; ++i) {
		if (saved.sampler_states[i])
			saved.sampler_states[i]->Release();
	}
}

void RunCustomShaderCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = &dynamic_cast<CommandListState &>(context);

	ID3D11Device *mOrigDevice1 = state->mOrigDevice1;
	ID3D11DeviceContext *mOrigContext1 = state->mOrigContext1;
	SavedCustomShaderState saved;
	bool saved_post;

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (custom_shader->max_executions_per_frame) {
		if (custom_shader->frame_no != G->timing.frame_no) {
			custom_shader->frame_no = G->timing.frame_no;
			custom_shader->executions_this_frame = 1;
		} else if (custom_shader->executions_this_frame++ >= custom_shader->max_executions_per_frame) {
			COMMAND_LIST_LOG(state, "  max_executions_per_frame exceeded\n");
			Profiling::max_executions_per_frame_exceeded++;

			return;
		}
	}

	custom_shader->substantiate(mOrigDevice1);

	// Assign custom shaders first before running the command lists, and restore them last. This is so that if someone was injecting a sequence of pixel shaders that all shared a common vertex shader we can avoid having to repeatedly save & restore the vertex shader by calling the next shader in sequence from the command list after the draw call.

	bind_custom_shaders(*custom_shader, mOrigContext1, saved);
	bind_custom_states(*custom_shader, mOrigDevice1, mOrigContext1, saved);

	// We save off the viewports unconditionally for now.
	// We could potentially skip this by flagging if a command list may alter them,
	// but that probably wouldn't buy us anything:
	mOrigContext1->RSGetViewports(&saved.num_viewports, saved.viewports);
	// Likewise, save off all RTVs, UAVs and DSVs unconditionally:
	save_om_state(state->mOrigContext1, &saved.om_state);

	// Run the command lists.
	// This should generally include a draw or dispatch call, or call out to another command list which does.
	// The reason for having a post command list is so that people can write 'ps-t100 = ResourceFoo;
	// post ps-t100 = null' and have it work.
	saved_post = state->post;
	state->post = false;
	RunD3D11Script(&custom_shader->command_list, state);
	state->post = true;
	RunD3D11Script(&custom_shader->post_command_list, state);
	state->post = saved_post;

	// Finally restore the original shaders
	restore_shaders(*custom_shader, mOrigContext1, saved);
	restore_states(*custom_shader, mOrigContext1, saved);

	mOrigContext1->RSSetViewports(saved.num_viewports, saved.viewports);

	// Rebinding the outputs unbinds any t slot that views them, so a pending write has to land first:
	FlushD3D11ScriptSlots(state);
	restore_om_state(mOrigContext1, &saved.om_state);
	state->slot_cache->OnOutputsChanged();

	// restore_om_state() rebinds the render targets, the depth target and the UAVs with one OMSetRenderTargetsAndUnorderedAccessViews() of its own,
	// so it is the one bind in a command list run that does not pass through SetResource().
	// A resolve of o#, oD or u# made while this custom shader ran describes what it bound, not what is bound now:
	invalidate_resolved_resources(state);

	release_saved_state(saved);
}

bool RunCustomShaderCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	return (custom_shader->command_list.noop() && custom_shader->post_command_list.noop());
}

void CommandPlaceholder::run(xxmi::ExecutionContext &context)
{
	LogOverlay(LOG_DIRE, "BUG: Placeholder command executed: %S\n", ini_line.c_str());
}

bool CommandPlaceholder::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	LogOverlayW(LOG_WARNING, L"Command not terminated\n - [%ls]\n", ini_line.c_str());
	return true;
}
