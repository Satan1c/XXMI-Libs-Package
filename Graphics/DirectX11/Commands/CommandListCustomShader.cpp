// Include before util.h (or any header that includes util.h) to get pretty version of LockResourceCreationMode:
#include "../../../Platform/Windows/Os/lock.h"

#include "CommandList.h"
#include "CommandListLog.h"

#include <DDSTextureLoader.h>
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string_view>
#include "../D3D11Device.h"
#include "../D3D11Context.h"
#include "Override.h"
#include "../Diagnostics/profiling.h"
#include "Platform/Windows/Profiling/ScopedPhaseTimer.h"
#include "../Diagnostics/Hunting.h"
#include "../../../Platform/Windows/Os/cursor.h"

#include <D3DCompiler.h>
#include "CommandListInternal.h"


#pragma region CustomShader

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

// The tracker keeps no class instances, so a shader bound with some is read from D3D itself:
template <class Shader,
	void (__stdcall ID3D11DeviceContext::*Get)(Shader **, ID3D11ClassInstance **, UINT *)>
static void save_shader(D3D11StateTracker &tracker, Stage stage, Shader **saved, saved_shader_inst *inst)
{
	if (tracker.HasClassInstances(stage)) {
		(tracker.Context()->*Get)(saved, inst->instances, &inst->num_instances);
		return;
	}

	*saved = static_cast<Shader *>(tracker.Shader(stage));
	if (*saved)
		(*saved)->AddRef();
}

template <class Shader,
	void (__stdcall ID3D11DeviceContext::*Set)(Shader *, ID3D11ClassInstance *const *, UINT)>
static void bind_shader(D3D11StateTracker &tracker, Stage stage, Shader *shader, ID3D11ClassInstance *const *instances, UINT num_instances)
{
	(tracker.Context()->*Set)(shader, instances, num_instances);
	tracker.RecordShader(stage, shader, num_instances);
}

void RunCustomShaderCommand::run(xxmi::ExecutionContext &context)
{
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	D3D11StateTracker &tracker = state->mContext->mTracker;
	ID3D11Device *mOrigDevice1 = state->mOrigDevice1;
	ID3D11DeviceContext *mOrigContext1 = state->mOrigContext1;
	ID3D11VertexShader *saved_vs = nullptr;
	ID3D11HullShader *saved_hs = nullptr;
	ID3D11DomainShader *saved_ds = nullptr;
	ID3D11GeometryShader *saved_gs = nullptr;
	ID3D11PixelShader *saved_ps = nullptr;
	ID3D11ComputeShader *saved_cs = nullptr;
	ID3D11BlendState *saved_blend = nullptr;
	ID3D11DepthStencilState *saved_depth_stencil = nullptr;
	ID3D11RasterizerState *saved_rs = nullptr;
	UINT num_viewports = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	D3D11_VIEWPORT saved_viewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	FLOAT saved_blend_factor[4];
	UINT saved_sample_mask;
	UINT saved_stencil_ref;
	bool saved_post;
	struct OMState om_state;
	UINT i;
	D3D11_PRIMITIVE_TOPOLOGY saved_topology;
	UINT num_sampler = D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT;
	ID3D11SamplerState* saved_sampler_states[D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT];

	for (UINT i = 0; i < D3D11_COMMONSHADER_SAMPLER_SLOT_COUNT; ++i)
	{
		saved_sampler_states[i] = nullptr;
	}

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

	saved_shader_inst vs_inst, hs_inst, ds_inst, gs_inst, ps_inst, cs_inst;

	// Assign custom shaders first before running the command lists, and restore them last. This is so that if someone was injecting a sequence of pixel shaders that all shared a common vertex shader we can avoid having to repeatedly save & restore the vertex shader by calling the next shader in sequence from the command list after the draw call.

	if (custom_shader->vs_override) {
		save_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSGetShader>(tracker, Stage::VS, &saved_vs, &vs_inst);
		bind_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSSetShader>(tracker, Stage::VS, custom_shader->vs, nullptr, 0);
	}
	if (custom_shader->hs_override) {
		save_shader<ID3D11HullShader, &ID3D11DeviceContext::HSGetShader>(tracker, Stage::HS, &saved_hs, &hs_inst);
		bind_shader<ID3D11HullShader, &ID3D11DeviceContext::HSSetShader>(tracker, Stage::HS, custom_shader->hs, nullptr, 0);
	}
	if (custom_shader->ds_override) {
		save_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSGetShader>(tracker, Stage::DS, &saved_ds, &ds_inst);
		bind_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSSetShader>(tracker, Stage::DS, custom_shader->ds, nullptr, 0);
	}
	if (custom_shader->gs_override) {
		save_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSGetShader>(tracker, Stage::GS, &saved_gs, &gs_inst);
		bind_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSSetShader>(tracker, Stage::GS, custom_shader->gs, nullptr, 0);
	}
	if (custom_shader->ps_override) {
		save_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSGetShader>(tracker, Stage::PS, &saved_ps, &ps_inst);
		bind_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSSetShader>(tracker, Stage::PS, custom_shader->ps, nullptr, 0);
	}
	if (custom_shader->cs_override) {
		save_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSGetShader>(tracker, Stage::CS, &saved_cs, &cs_inst);
		bind_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSSetShader>(tracker, Stage::CS, custom_shader->cs, nullptr, 0);
	}
	if (custom_shader->blend_override) {
		xxmi::d3d11::BlendBinding blend = tracker.BlendState();
		saved_blend = blend.state;
		std::copy_n(blend.factor, 4, saved_blend_factor);
		saved_sample_mask = blend.sample_mask;
		if (saved_blend)
			saved_blend->AddRef();
		custom_shader->merge_blend_states(saved_blend, saved_blend_factor, saved_sample_mask, mOrigDevice1);
		mOrigContext1->OMSetBlendState(custom_shader->blend_state, custom_shader->blend_factor, custom_shader->blend_sample_mask);
		tracker.RecordBlendState(custom_shader->blend_state, custom_shader->blend_factor, custom_shader->blend_sample_mask);
	}
	if (custom_shader->depth_stencil_override) {
		xxmi::d3d11::DepthStencilBinding depth_stencil = tracker.DepthStencilState();
		saved_depth_stencil = depth_stencil.state;
		saved_stencil_ref = depth_stencil.stencil_ref;
		if (saved_depth_stencil)
			saved_depth_stencil->AddRef();
		custom_shader->merge_depth_stencil_states(saved_depth_stencil, saved_stencil_ref, mOrigDevice1);
		mOrigContext1->OMSetDepthStencilState(custom_shader->depth_stencil_state, custom_shader->stencil_ref);
		tracker.RecordDepthStencilState(custom_shader->depth_stencil_state, custom_shader->stencil_ref);
	}
	if (custom_shader->rs_override) {
		saved_rs = tracker.RasterizerState();
		if (saved_rs)
			saved_rs->AddRef();
		custom_shader->merge_rasterizer_states(saved_rs, mOrigDevice1);
		mOrigContext1->RSSetState(custom_shader->rs_state);
		tracker.RecordRasterizerState(custom_shader->rs_state);
	}
	if (custom_shader->topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) {
		saved_topology = tracker.Topology();
		mOrigContext1->IASetPrimitiveTopology(custom_shader->topology);
		tracker.RecordTopology(custom_shader->topology);
	}
	if (custom_shader->sampler_override) {
		tracker.Samplers(Stage::PS, 0, num_sampler, saved_sampler_states);
		add_ref_slots(saved_sampler_states, num_sampler);
		mOrigContext1->PSSetSamplers(0, 1, &custom_shader->sampler_state); //just one slot for the moment TODO: allow more via *.ini file
		tracker.RecordSamplers(Stage::PS, 0, 1, &custom_shader->sampler_state);
	}
	// We save off the viewports unconditionally for now. We could potentially skip this by flagging if a command list may alter them,
	// but that probably wouldn't buy us anything:
	num_viewports = tracker.Viewports(num_viewports, saved_viewports);
	// Likewise, save off all RTVs, UAVs and DSVs unconditionally:
	save_om_state(tracker, &om_state);

	// Run the command lists. This should generally include a draw or dispatch call, or call out to another command list which does.
	// The reason for having a post command list is so that people can write 'ps-t100 = ResourceFoo;
	// post ps-t100 = null' and have it work.
	saved_post = state->post;
	state->post = false;
	RunD3D11Script(&custom_shader->command_list, state);
	state->post = true;
	RunD3D11Script(&custom_shader->post_command_list, state);
	state->post = saved_post;

	// Binds recorded by the lists go out while the custom shader is still bound, as they would have been made:
	FlushD3D11ScriptSlots(state);

	// Finally restore the original shaders
	if (custom_shader->vs_override)
		bind_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSSetShader>(tracker, Stage::VS, saved_vs, vs_inst.instances, vs_inst.num_instances);
	if (custom_shader->hs_override)
		bind_shader<ID3D11HullShader, &ID3D11DeviceContext::HSSetShader>(tracker, Stage::HS, saved_hs, hs_inst.instances, hs_inst.num_instances);
	if (custom_shader->ds_override)
		bind_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSSetShader>(tracker, Stage::DS, saved_ds, ds_inst.instances, ds_inst.num_instances);
	if (custom_shader->gs_override)
		bind_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSSetShader>(tracker, Stage::GS, saved_gs, gs_inst.instances, gs_inst.num_instances);
	if (custom_shader->ps_override)
		bind_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSSetShader>(tracker, Stage::PS, saved_ps, ps_inst.instances, ps_inst.num_instances);
	if (custom_shader->cs_override)
		bind_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSSetShader>(tracker, Stage::CS, saved_cs, cs_inst.instances, cs_inst.num_instances);
	if (custom_shader->blend_override) {
		mOrigContext1->OMSetBlendState(saved_blend, saved_blend_factor, saved_sample_mask);
		tracker.RecordBlendState(saved_blend, saved_blend_factor, saved_sample_mask);
	}
	if (custom_shader->depth_stencil_override) {
		mOrigContext1->OMSetDepthStencilState(saved_depth_stencil, saved_stencil_ref);
		tracker.RecordDepthStencilState(saved_depth_stencil, saved_stencil_ref);
	}
	if (custom_shader->rs_override) {
		mOrigContext1->RSSetState(saved_rs);
		tracker.RecordRasterizerState(saved_rs);
	}
	if (custom_shader->topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) {
		mOrigContext1->IASetPrimitiveTopology(saved_topology);
		tracker.RecordTopology(saved_topology);
	}
	if (custom_shader->sampler_override) {
		mOrigContext1->PSSetSamplers(0, num_sampler, saved_sampler_states);
		tracker.RecordSamplers(Stage::PS, 0, num_sampler, saved_sampler_states);
	}

	mOrigContext1->RSSetViewports(num_viewports, saved_viewports);
	tracker.RecordViewports(num_viewports, saved_viewports);

	restore_om_state(tracker, &om_state);

	// restore_om_state() rebinds the render targets, the depth target and the UAVs with one OMSetRenderTargetsAndUnorderedAccessViews() of its own,
	// so it is the one bind in a command list run that does not pass through SetResource().
	// A resolve of o#, oD or u# made while this custom shader ran describes what it bound, not what is bound now:
	invalidate_resolved_resources(state);

	if (saved_vs)
		saved_vs->Release();
	if (saved_hs)
		saved_hs->Release();
	if (saved_ds)
		saved_ds->Release();
	if (saved_gs)
		saved_gs->Release();
	if (saved_ps)
		saved_ps->Release();
	if (saved_cs)
		saved_cs->Release();
	if (saved_blend)
		saved_blend->Release();
	if (saved_depth_stencil)
		saved_depth_stencil->Release();
	if (saved_rs)
		saved_rs->Release();

	for (i = 0; i < num_sampler; ++i) {
		if (saved_sampler_states[i])
			saved_sampler_states[i]->Release();
	}
}

bool RunCustomShaderCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	return (custom_shader->command_list.noop() && custom_shader->post_command_list.noop());
}

#pragma endregion CustomShader
