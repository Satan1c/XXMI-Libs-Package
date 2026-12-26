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
#include "Graphics/DirectX11/Commands/SavedComputeSlots.h"

void PresetCommand::run(xxmi::ExecutionContext &context)
{
	const CommandListState *state = EnterD3D11Command(context, keeps_binds);

	COMMAND_LIST_LOG(state, "%S\n", ini_line.c_str());

	if (exclude)
		preset->Exclude();
	else
		preset->Trigger(this);
}

static UINT get_vertex_count_from_current_vb(xxmi::d3d11::D3D11StateTracker &tracker)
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
	tracker.VertexBuffers(0, 1, &vb, &stride, &offset);
	if (!vb)
		return 0;

	vb->GetDesc(&desc);

	if (!stride || offset >= desc.ByteWidth)
		return 0;

	return (desc.ByteWidth - offset) / stride;
}

static UINT get_index_count_from_current_ib(xxmi::d3d11::D3D11StateTracker &tracker)
{
	const xxmi::d3d11::IndexBufferBinding index = tracker.IndexBuffer();
	ID3D11Buffer *ib = index.buffer;
	D3D11_BUFFER_DESC desc;
	const DXGI_FORMAT format = index.format;
	const UINT offset = index.offset;

	if (!ib)
		return 0;

	ib->GetDesc(&desc);

	if (offset >= desc.ByteWidth)
		return 0;

	switch(format) {
		case DXGI_FORMAT_R16_UINT:
			return (desc.ByteWidth - offset) / 2;
		case DXGI_FORMAT_R32_UINT:
			return (desc.ByteWidth - offset) / 4;
	}

	return 0;
}

static UINT instance_count_from_caller(const DrawCallInfo &info)
{
	const bool instanced = info.type == DrawCall::DrawInstanced || info.type == DrawCall::DrawIndexedInstanced;

	// Only an instanced call fills in the count, and its 0 means that the game draws nothing:
	return instanced ? info.InstanceCount : 1;
}

void DrawCommand::WarnNotABuffer()
{
	if (warned_not_a_buffer.exchange(true))
		return;

	LogOverlayW(LOG_WARNING, L"The arguments of an indirect draw must be in a buffer, so the draw is skipped\n - [%ls]\n", ini_line.c_str());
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

	D3D11_RESOURCE_DIMENSION dimension;
	resource->GetType(&dimension);

	if (dimension != D3D11_RESOURCE_DIMENSION_BUFFER) {
		COMMAND_LIST_LOG(state, "[%S] %s(%p, %u) -> NOT A BUFFER\n",
				ini_section.c_str(), name, resource, arg);
		WarnNotABuffer();
		resource->Release();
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
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	xxmi::d3d11::D3D11Context *mContext = state->mContext;
	ID3D11DeviceContext *mOrigContext1 = state->mOrigContext1;
	const DrawCallInfo *info = state->call_info;
	UINT auto_count = 0;
	UINT instance_count = 0;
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
			auto_count = get_vertex_count_from_current_vb(mContext->mTracker);
			COMMAND_LIST_LOG(state, "[%S] draw = auto -> Draw(%u, 0)\n", ini_section.c_str(), auto_count);
			if (auto_count)
				mOrigContext1->Draw(auto_count, 0);
			else
				COMMAND_LIST_LOG(state, "  Unable to determine vertex count\n");
			break;
		case DrawCommandType::AUTO_INDEX_COUNT:
			auto_count = get_index_count_from_current_ib(mContext->mTracker);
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
			auto_count = get_index_count_from_current_ib(mContext->mTracker);
			instance_count = instance_count_from_caller(*info);
			COMMAND_LIST_LOG(state, "[%S] drawindexedinstanced = auto -> DrawIndexedInstanced(%u, %u, 0, 0, %u)\n", ini_section.c_str(), auto_count, instance_count, info->FirstInstance);
			if (auto_count)
				mOrigContext1->DrawIndexedInstanced(auto_count, instance_count, 0, 0, info->FirstInstance);
			else
				COMMAND_LIST_LOG(state, "  Unable to determine index count\n");
			break;
	}

	// These calls go to the original context, past the hooks that invalidate.
	// A from_caller call is only known inside the switch, so both kinds are invalidated.
	mContext->InvalidateDrawWrites();
	mContext->InvalidateDispatchWrites();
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

// The tracker keeps no class instances, so a shader bound with some is read from D3D itself:
template <class Shader,
	void (__stdcall ID3D11DeviceContext::*Get)(Shader **, ID3D11ClassInstance **, UINT *)>
static void save_shader(D3D11StateTracker &tracker, const Stage stage, Shader **saved, saved_shader_inst *inst)
{
	if (tracker.HasClassInstances(stage)) {
		inst->num_instances = ARRAYSIZE(inst->instances);
		(tracker.Context()->*Get)(saved, inst->instances, &inst->num_instances);
		return;
	}

	*saved = static_cast<Shader *>(tracker.Shader(stage));
	if (*saved)
		(*saved)->AddRef();
}

template <class Shader,
	void (__stdcall ID3D11DeviceContext::*Set)(Shader *, ID3D11ClassInstance *const *, UINT)>
static void bind_shader(D3D11StateTracker &tracker, const Stage stage, Shader *shader, ID3D11ClassInstance *const *instances, const UINT num_instances)
{
	(tracker.Context()->*Set)(shader, instances, num_instances);
	tracker.RecordShader(stage, shader, num_instances);
}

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

static void bind_custom_shaders(CustomShader &shader, D3D11StateTracker &tracker, SavedCustomShaderState &saved)
{
	if (shader.vs_override) {
		save_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSGetShader>(tracker, Stage::VS, &saved.vs, &saved.vs_inst);
		bind_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSSetShader>(tracker, Stage::VS, shader.vs, nullptr, 0);
	}

	if (shader.hs_override) {
		save_shader<ID3D11HullShader, &ID3D11DeviceContext::HSGetShader>(tracker, Stage::HS, &saved.hs, &saved.hs_inst);
		bind_shader<ID3D11HullShader, &ID3D11DeviceContext::HSSetShader>(tracker, Stage::HS, shader.hs, nullptr, 0);
	}

	if (shader.ds_override) {
		save_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSGetShader>(tracker, Stage::DS, &saved.ds, &saved.ds_inst);
		bind_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSSetShader>(tracker, Stage::DS, shader.ds, nullptr, 0);
	}

	if (shader.gs_override) {
		save_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSGetShader>(tracker, Stage::GS, &saved.gs, &saved.gs_inst);
		bind_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSSetShader>(tracker, Stage::GS, shader.gs, nullptr, 0);
	}

	if (shader.ps_override) {
		save_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSGetShader>(tracker, Stage::PS, &saved.ps, &saved.ps_inst);
		bind_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSSetShader>(tracker, Stage::PS, shader.ps, nullptr, 0);
	}

	if (shader.cs_override) {
		save_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSGetShader>(tracker, Stage::CS, &saved.cs, &saved.cs_inst);
		bind_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSSetShader>(tracker, Stage::CS, shader.cs, nullptr, 0);
	}
}

static void bind_custom_states(CustomShader &shader, D3D11StateTracker &tracker, ID3D11Device *device,
		ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	// A state is null when it could not be created, and binding null would set the D3D11 default:
	// the bound state stays instead, as if the section did not set one.
	if (shader.blend_override) {
		xxmi::d3d11::BlendBinding blend = tracker.BlendState();

		saved.blend = blend.state;
		std::copy_n(blend.factor, 4, saved.blend_factor);
		saved.sample_mask = blend.sample_mask;

		if (saved.blend)
			saved.blend->AddRef();
		shader.merge_blend_states(saved.blend, saved.blend_factor, saved.sample_mask, device);
		if (shader.blend_state) {
			context->OMSetBlendState(shader.blend_state, shader.blend_factor, shader.blend_sample_mask);
			tracker.RecordBlendState(shader.blend_state, shader.blend_factor, shader.blend_sample_mask);
		}
	}

	if (shader.depth_stencil_override) {
		const xxmi::d3d11::DepthStencilBinding depth_stencil = tracker.DepthStencilState();

		saved.depth_stencil = depth_stencil.state;
		saved.stencil_ref = depth_stencil.stencil_ref;

		if (saved.depth_stencil)
			saved.depth_stencil->AddRef();
		shader.merge_depth_stencil_states(saved.depth_stencil, saved.stencil_ref, device);
		if (shader.depth_stencil_state) {
			context->OMSetDepthStencilState(shader.depth_stencil_state, shader.stencil_ref);
			tracker.RecordDepthStencilState(shader.depth_stencil_state, shader.stencil_ref);
		}
	}

	if (shader.rs_override) {
		saved.rs = tracker.RasterizerState();

		if (saved.rs)
			saved.rs->AddRef();
		shader.merge_rasterizer_states(saved.rs, device);
		if (shader.rs_state) {
			context->RSSetState(shader.rs_state);
			tracker.RecordRasterizerState(shader.rs_state);
		}
	}

	if (shader.topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) {
		saved.topology = tracker.Topology();
		context->IASetPrimitiveTopology(shader.topology);
		tracker.RecordTopology(shader.topology);
	}

	if (shader.sampler_override) {
		tracker.Samplers(Stage::PS, 0, num_sampler, saved.sampler_states);
		add_ref_slots(saved.sampler_states, num_sampler);
		if (shader.sampler_state) {
			context->PSSetSamplers(0, 1, &shader.sampler_state); //just one slot for the moment TODO: allow more via *.ini file
			tracker.RecordSamplers(Stage::PS, 0, 1, &shader.sampler_state);
		}
	}
}

static void restore_shaders(CustomShader &shader, D3D11StateTracker &tracker, SavedCustomShaderState &saved)
{
	if (shader.vs_override)
		bind_shader<ID3D11VertexShader, &ID3D11DeviceContext::VSSetShader>(tracker, Stage::VS, saved.vs, saved.vs_inst.instances, saved.vs_inst.num_instances);

	if (shader.hs_override)
		bind_shader<ID3D11HullShader, &ID3D11DeviceContext::HSSetShader>(tracker, Stage::HS, saved.hs, saved.hs_inst.instances, saved.hs_inst.num_instances);

	if (shader.ds_override)
		bind_shader<ID3D11DomainShader, &ID3D11DeviceContext::DSSetShader>(tracker, Stage::DS, saved.ds, saved.ds_inst.instances, saved.ds_inst.num_instances);

	if (shader.gs_override)
		bind_shader<ID3D11GeometryShader, &ID3D11DeviceContext::GSSetShader>(tracker, Stage::GS, saved.gs, saved.gs_inst.instances, saved.gs_inst.num_instances);

	if (shader.ps_override)
		bind_shader<ID3D11PixelShader, &ID3D11DeviceContext::PSSetShader>(tracker, Stage::PS, saved.ps, saved.ps_inst.instances, saved.ps_inst.num_instances);

	if (shader.cs_override)
		bind_shader<ID3D11ComputeShader, &ID3D11DeviceContext::CSSetShader>(tracker, Stage::CS, saved.cs, saved.cs_inst.instances, saved.cs_inst.num_instances);
}

static void restore_states(CustomShader &shader, D3D11StateTracker &tracker, ID3D11DeviceContext *context, SavedCustomShaderState &saved)
{
	if (shader.blend_override) {
		context->OMSetBlendState(saved.blend, saved.blend_factor, saved.sample_mask);
		tracker.RecordBlendState(saved.blend, saved.blend_factor, saved.sample_mask);
	}

	if (shader.depth_stencil_override) {
		context->OMSetDepthStencilState(saved.depth_stencil, saved.stencil_ref);
		tracker.RecordDepthStencilState(saved.depth_stencil, saved.stencil_ref);
	}

	if (shader.rs_override) {
		context->RSSetState(saved.rs);
		tracker.RecordRasterizerState(saved.rs);
	}

	if (shader.topology != D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED) {
		context->IASetPrimitiveTopology(saved.topology);
		tracker.RecordTopology(saved.topology);
	}

	if (shader.sampler_override) {
		context->PSSetSamplers(0, num_sampler, saved.sampler_states);
		tracker.RecordSamplers(Stage::PS, 0, num_sampler, saved.sampler_states);
	}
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
	CommandListState *state = EnterD3D11Command(context, keeps_binds);

	D3D11StateTracker &tracker = state->mContext->mTracker;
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
	bind_custom_shaders(*custom_shader, tracker, saved);
	bind_custom_states(*custom_shader, tracker, mOrigDevice1, mOrigContext1, saved);

	// We save off the viewports unconditionally for now.
	// We could potentially skip this by flagging if a command list may alter them,
	// but that probably wouldn't buy us anything:
	saved.num_viewports = tracker.Viewports(saved.num_viewports, saved.viewports);
	// Likewise, save off all RTVs, UAVs and DSVs unconditionally:
	save_om_state(tracker, &saved.om_state);
	SavedComputeSlots saved_compute_slots(state, custom_shader->writes_compute_slots);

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

	// Binds recorded by the lists go out while the custom shader is still bound, as they would have been made:
	FlushD3D11ScriptSlots(state);

	// Finally restore the original shaders
	restore_shaders(*custom_shader, tracker, saved);
	restore_states(*custom_shader, tracker, mOrigContext1, saved);

	mOrigContext1->RSSetViewports(saved.num_viewports, saved.viewports);
	tracker.RecordViewports(saved.num_viewports, saved.viewports);

	restore_om_state(tracker, &saved.om_state);
	saved_compute_slots.Restore();

	// restore_om_state() rebinds the render targets, the depth target and the UAVs with one OMSetRenderTargetsAndUnorderedAccessViews() of its own,
	// and the compute slots are restored the same way, so these binds do not pass through SetResource().
	// A resolve of o#, oD, u# or a cs slot made while this custom shader ran describes what it bound, not what is bound now:
	invalidate_resolved_resources(state);

	release_saved_state(saved);
}

bool RunCustomShaderCommand::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	return (custom_shader->command_list.noop() && custom_shader->post_command_list.noop());
}

void CommandPlaceholder::run(xxmi::ExecutionContext &context)
{
	EnterD3D11Command(context, keeps_binds);

	LogOverlay(LOG_DIRE, "BUG: Placeholder command executed: %S\n", ini_line.c_str());
}

bool CommandPlaceholder::noop(bool post, bool ignore_cto_pre, bool ignore_cto_post)
{
	LogOverlayW(LOG_WARNING, L"Command not terminated\n - [%ls]\n", ini_line.c_str());
	return true;
}
